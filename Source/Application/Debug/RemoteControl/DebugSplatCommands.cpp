#include "Application/Debug/RemoteControl/DebugSplatCommands.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Renderer/Particles/GaussianSplatCloud.h"
#include "Renderer/Runtime/Renderer.h"

#include <atomic>
#include <chrono>
#include <iomanip>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        constexpr const char* kUsage =
            "ERR usage: splat [info] | load <path.ply> [sh=0..3] | off | selftest";

        // A .ply of a trained scene is hundreds of MB: it is parsed on a worker so the command returns within the
        // debug pipe's 5 s, and uploaded on the main thread by the next `splat info`.
        struct SplatLoad
        {
            std::string path;
            uint32_t maxShDegree = 3;
            GaussianSplatData data;
            double loadMs = 0.0;
            bool ok = false;
            std::string error;
        };

        struct SplatCommandState
        {
            std::mutex mutex;
            std::thread worker;
            std::atomic<bool> running{ false };
            std::shared_ptr<SplatLoad> finished;    // parsed, waiting for the upload
            // What `splat info` reports about the scene on the GPU (or the last failure).
            std::string path;
            uint32_t fileShDegree = 0;
            double loadMs = 0.0;
            float boundsMin[3] = {};
            float boundsMax[3] = {};
            std::string lastError;

            ~SplatCommandState()
            {
                if (worker.joinable()) {
                    worker.join();
                }
            }
        };

        SplatCommandState& State()
        {
            static SplatCommandState state;
            return state;
        }

        void RunLoad(std::shared_ptr<SplatLoad> load)
        {
            const auto start = std::chrono::steady_clock::now();
            // An exception leaving the worker would terminate the app; report it through splat info instead.
            try {
                load->ok = LoadGaussianSplatPly(load->path, load->maxShDegree, load->data, load->error);
            } catch (const std::exception& e) {
                load->data = GaussianSplatData{};
                load->ok = false;
                load->error = std::string("load failed: ") + e.what();
            }
            load->loadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            SplatCommandState& state = State();
            std::lock_guard<std::mutex> lock(state.mutex);
            state.finished = std::move(load);
            state.running = false;
        }

        // Uploads a finished load, if any. Main thread only (waits for the GPU).
        void UploadFinished(RenderEngine& renderer)
        {
            SplatCommandState& state = State();
            std::shared_ptr<SplatLoad> load;
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                load = std::move(state.finished);
            }
            if (!load) {
                return;
            }
            if (state.worker.joinable()) {
                state.worker.join();
            }
            std::string error = load->error;
            if (load->ok && !renderer.SetGaussianSplats(load->data, error)) {
                load->ok = false;
            }
            if (!load->ok) {
                state.lastError = load->path + ": " + error;
                return;
            }
            state.lastError.clear();
            state.path = load->path;
            state.fileShDegree = load->data.fileShDegree;
            state.loadMs = load->loadMs;
            for (int a = 0; a < 3; ++a) {
                state.boundsMin[a] = load->data.boundsMin[a];
                state.boundsMax[a] = load->data.boundsMax[a];
            }
        }

        std::string StatusLine(RenderEngine& renderer)
        {
            UploadFinished(renderer);
            const SplatCommandState& state = State();
            uint32_t count = 0, shDegree = 0;
            double uploadMs = 0.0, sortMs = 0.0;
            uint64_t sorts = 0;
            renderer.GetGaussianSplatStats(count, shDegree, uploadMs, sortMs, sorts);

            std::ostringstream out;
            out << std::fixed << std::setprecision(2);
            if (!state.lastError.empty()) {
                out << "ERR " << state.lastError << " | ";
            } else {
                out << "OK ";
            }
            out << "state=" << (state.running ? "loading" : count != 0 ? "loaded" : "empty");
            if (count != 0) {
                out << " count=" << count << " sh=" << shDegree << " fileSh=" << state.fileShDegree
                    << " loadMs=" << state.loadMs << " uploadMs=" << uploadMs << " sortMs=" << sortMs
                    << " sorts=" << sorts << " inGraph=" << (renderer.IsGaussianSplatsInGraph() ? 1 : 0)
                    << std::setprecision(3)
                    << " bounds=" << state.boundsMin[0] << "," << state.boundsMin[1] << "," << state.boundsMin[2]
                    << ".." << state.boundsMax[0] << "," << state.boundsMax[1] << "," << state.boundsMax[2]
                    << " path=" << state.path;
            }
            return out.str();
        }

        std::string StartLoad(const std::vector<std::string>& args)
        {
            SplatCommandState& state = State();
            if (state.running) {
                return "ERR a splat load is running; poll `splat info`";
            }
            // The path may contain spaces (the registry splits on whitespace); an optional sh=N comes last.
            size_t last = args.size();
            uint32_t maxShDegree = 3;
            if (last > 2 && args[last - 1].rfind("sh=", 0) == 0) {
                const std::optional<int> sh = ParseInt(args[last - 1].substr(3));
                if (!sh || *sh < 0 || *sh > 3) {
                    return "ERR sh must be 0..3";
                }
                maxShDegree = static_cast<uint32_t>(*sh);
                --last;
            }
            std::vector<std::string> pathTokens(args.begin(), args.begin() + last);
            const std::string path = JoinFrom(pathTokens, 1);
            if (path.empty()) {
                return kUsage;
            }

            auto load = std::make_shared<SplatLoad>();
            load->path = path;
            load->maxShDegree = maxShDegree;
            {
                std::lock_guard<std::mutex> lock(state.mutex);
                state.finished.reset();    // an unread earlier result is superseded
            }
            if (state.worker.joinable()) {
                state.worker.join();
            }
            state.running = true;
            state.worker = std::thread(RunLoad, load);
            return "OK loading " + path + " (poll `splat info`)";
        }
    }

    void RegisterSplatCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("splat",
            "[info] | load <path.ply> [sh=0..3] | off | selftest - 3D Gaussian Splatting scene (INRIA binary .ply), "
            "loaded on a worker (poll `splat info`, which also uploads it), CPU-sorted, DX12 only",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const std::string sub = args.empty() ? "info" : ToLower(args[0]);
                if (sub == "load") {
                    return StartLoad(args);
                }
                if (args.size() > 1) {
                    return kUsage;
                }
                if (sub == "info" || sub == "status") {
                    return StatusLine(renderer);
                }
                if (sub == "off") {
                    if (State().running) {
                        return "ERR a splat load is running; poll `splat info` first";
                    }
                    {
                        std::lock_guard<std::mutex> lock(State().mutex);
                        State().finished.reset();   // a parsed but not uploaded scene is dropped too
                    }
                    renderer.ClearGaussianSplats();
                    State().lastError.clear();
                    return StatusLine(renderer);
                }
                if (sub == "selftest") {
                    return RunGaussianSplatSelfTest();
                }
                return kUsage;
            });
    }
}
