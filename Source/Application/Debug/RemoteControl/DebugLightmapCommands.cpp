#include "Application/Debug/RemoteControl/DebugLightmapCommands.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Capture/PngWriter.h"
#include "Renderer/Lightmap/LightmapSelfTest.h"
#include "Renderer/Lightmap/LightmapTexelBake.h"
#include "Renderer/Lightmap/LightmapUnwrap.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <iomanip>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace SasamiEngine::Application::Debug
{
    namespace
    {
        namespace LM = Renderer::Lightmap;

        // Result of the last `lightmap scene`. Kept here until a renderer-side owner exists (L2):
        // the meshes are held by shared pointer so the build stays valid if the scene changes.
        struct LightmapSceneBuild
        {
            std::vector<std::shared_ptr<const Mesh>> meshes;
            std::vector<LM::LightmapUnwrapInput> inputs; // point into `meshes`
            std::vector<std::string> labels;             // "model/mesh[/instance]"
            LM::LightmapUnwrapSettings unwrapSettings;
            LM::LightmapTexelBakeSettings bakeSettings;
            LM::LightmapAtlasLayout layout;
            LM::LightmapTexelBake bake;
            size_t triangles = 0;
            size_t outputVertices = 0;
            size_t sourceVertices = 0;
            double unwrapMs = 0.0;
            double bakeMs = 0.0;
            bool ok = false;
            std::string error;
        };

        struct LightmapCommandState
        {
            std::mutex mutex;
            std::thread worker;
            std::atomic<bool> running{ false };
            std::chrono::steady_clock::time_point started;
            std::shared_ptr<LightmapSceneBuild> latest; // finished build (ok or failed)

            ~LightmapCommandState()
            {
                if (worker.joinable())
                    worker.join();
            }
        };

        LightmapCommandState& State()
        {
            static LightmapCommandState state;
            return state;
        }

        void Multiply(const float a[16], const float b[16], float out[16])
        {
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 4; ++c) {
                    float sum = 0.0f;
                    for (int k = 0; k < 4; ++k)
                        sum += a[r * 4 + k] * b[k * 4 + c];
                    out[r * 4 + c] = sum;
                }
            }
        }

        void RunBuild(std::shared_ptr<LightmapSceneBuild> build)
        {
            const auto t0 = std::chrono::steady_clock::now();
            build->ok = LM::UnwrapLightmapAtlas(build->inputs, build->unwrapSettings, build->layout, &build->error);
            const auto t1 = std::chrono::steady_clock::now();
            build->unwrapMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
            if (build->ok) {
                build->ok = LM::BakeLightmapTexels(build->inputs, build->layout, build->bakeSettings, build->bake, &build->error);
                build->bakeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
                for (const LM::LightmapMeshLayout& mesh : build->layout.meshes)
                    build->outputVertices += mesh.sourceVertex.size();
            }

            LightmapCommandState& state = State();
            std::lock_guard<std::mutex> lock(state.mutex);
            state.latest = std::move(build);
            state.running = false;
        }

        std::string Describe(const LightmapSceneBuild& build)
        {
            std::ostringstream out;
            out << std::fixed << std::setprecision(3);
            if (!build.ok) {
                out << "ERR " << build.error << " meshes=" << build.inputs.size() << " unwrapMs=" << build.unwrapMs;
                return out.str();
            }
            const LM::LightmapTexelBake& bake = build.bake;
            out << "OK meshes=" << build.inputs.size() << " tris=" << build.triangles
                << " verts=" << build.sourceVertices << "->" << build.outputVertices
                << " page=" << build.layout.width << "x" << build.layout.height
                << " tpu=" << build.layout.texelsPerUnit << " charts=" << build.layout.chartCount
                << " util=" << build.layout.utilization
                << " covered=" << bake.coveredTexels << " dilated=" << bake.dilatedTexels
                << " overlap=" << bake.overlapTexels << " degenerate=" << bake.degenerateTriangles
                << " unwrapMs=" << build.unwrapMs << " bakeMs=" << build.bakeMs;
            return out.str();
        }

        std::string StartSceneBuild(ApplicationCore& app, const std::vector<std::string>& args)
        {
            LightmapCommandState& state = State();
            if (state.running)
                return "ERR a lightmap build is running; poll `lightmap status`";

            std::map<std::string, std::string> values;
            if (!ParseKeyValues(args, { "tpu", "res", "padding", "dilate", "model", "iter", "brute" }, values))
                return "ERR usage: lightmap scene [tpu=<texels per unit>] [res=<page>] [padding=N] [dilate=N] [model=<i>] [iter=N] [brute=0|1]";

            auto build = std::make_shared<LightmapSceneBuild>();
            if (values.count("tpu")) {
                const std::optional<float> tpu = ParsePositiveFloat(values["tpu"]);
                if (!tpu)
                    return "ERR tpu must be > 0";
                build->unwrapSettings.texelsPerUnit = *tpu;
            }
            if (values.count("res")) {
                const std::optional<uint32_t> res = ParseUintInRange(values["res"], 16, 8192);
                if (!res)
                    return "ERR res must be 16..8192";
                build->unwrapSettings.resolution = *res;
            }
            if (values.count("padding")) {
                const std::optional<uint32_t> padding = ParseUintInRange(values["padding"], 0, 16);
                if (!padding)
                    return "ERR padding must be 0..16";
                build->unwrapSettings.padding = *padding;
            }
            if (values.count("dilate")) {
                const std::optional<uint32_t> dilate = ParseUintInRange(values["dilate"], 0, 16);
                if (!dilate)
                    return "ERR dilate must be 0..16";
                build->bakeSettings.dilateTexels = *dilate;
            }
            if (values.count("iter")) {
                const std::optional<uint32_t> iter = ParseUintInRange(values["iter"], 1, 16);
                if (!iter)
                    return "ERR iter must be 1..16";
                build->unwrapSettings.chartIterations = *iter;
            }
            if (values.count("brute")) {
                const std::optional<uint32_t> brute = ParseUintInRange(values["brute"], 0, 1);
                if (!brute)
                    return "ERR brute must be 0 or 1";
                build->unwrapSettings.bruteForcePack = *brute == 1;
            }
            std::optional<uint32_t> onlyModel;
            const std::vector<StaticModel*> models = app.GetStaticModels();
            if (values.count("model")) {
                onlyModel = ParseUintInRange(values["model"], 0, models.empty() ? 0u : static_cast<uint32_t>(models.size() - 1));
                if (!onlyModel || models.empty())
                    return "ERR model index out of range";
            }

            // Snapshot on the main thread: world = local * instance * component (row vectors).
            for (size_t modelIndex = 0; modelIndex < models.size(); ++modelIndex) {
                if (!models[modelIndex] || (onlyModel && *onlyModel != modelIndex))
                    continue;
                const MeshComponent& component = models[modelIndex]->MeshComponentRef();
                const std::vector<MeshComponent::InstanceTransform>& instances = component.GetInstanceTransforms();
                const std::vector<MeshComponent::StaticMeshSource>& sources = component.GetStaticMeshSources();
                for (size_t meshIndex = 0; meshIndex < sources.size(); ++meshIndex) {
                    const MeshComponent::StaticMeshSource& source = sources[meshIndex];
                    // Dynamic-vertex meshes are rewritten every frame; their CPU copy is not what is drawn.
                    if (!source.mesh || source.dynamicVertices || source.mesh->indices.empty())
                        continue;
                    const size_t placements = instances.empty() ? 1 : instances.size();
                    for (size_t instance = 0; instance < placements; ++instance) {
                        LM::LightmapUnwrapInput input;
                        input.mesh = source.mesh.get();
                        if (instances.empty()) {
                            Multiply(source.localTransform, component.GetModelMatrix(), input.objectToWorld);
                        }
                        else {
                            float localInstance[16];
                            Multiply(source.localTransform, instances[instance].data(), localInstance);
                            Multiply(localInstance, component.GetModelMatrix(), input.objectToWorld);
                        }
                        build->meshes.push_back(source.mesh);
                        build->inputs.push_back(input);
                        std::ostringstream label;
                        label << modelIndex << '/' << meshIndex;
                        if (!instances.empty())
                            label << '/' << instance;
                        build->labels.push_back(label.str());
                        build->triangles += source.mesh->indices.size() / 3;
                        build->sourceVertices += source.mesh->vertices.size();
                    }
                }
            }
            if (build->inputs.empty())
                return "ERR no static meshes with indices";

            if (state.worker.joinable())
                state.worker.join();
            state.running = true;
            state.started = std::chrono::steady_clock::now();
            state.worker = std::thread(RunBuild, build);

            std::ostringstream out;
            out << "OK started meshes=" << build->inputs.size() << " tris=" << build->triangles
                << " (poll `lightmap status`)";
            return out.str();
        }

        uint32_t HashColor(uint32_t value)
        {
            value ^= value >> 16;
            value *= 0x7feb352du;
            value ^= value >> 15;
            value *= 0x846ca68bu;
            value ^= value >> 16;
            return value | 0x404040u; // keep every channel visibly above black
        }

        std::string WritePng(const LightmapSceneBuild& build, const std::string& path, const std::string& mode)
        {
            const LM::LightmapTexelBake& bake = build.bake;
            std::vector<uint8_t> bgra(static_cast<size_t>(bake.width) * bake.height * 4, 0);
            for (size_t texel = 0; texel < bake.state.size(); ++texel) {
                uint8_t* px = &bgra[texel * 4];
                px[3] = 255;
                if (bake.state[texel] == LM::LightmapTexelState::Empty)
                    continue;
                float rgb[3];
                if (mode == "chart") {
                    const uint32_t color = HashColor(bake.mesh[texel] * 0x9e3779b9u + 1u);
                    rgb[0] = static_cast<float>((color >> 16) & 0xff) / 255.0f;
                    rgb[1] = static_cast<float>((color >> 8) & 0xff) / 255.0f;
                    rgb[2] = static_cast<float>(color & 0xff) / 255.0f;
                }
                else {
                    for (int c = 0; c < 3; ++c)
                        rgb[c] = bake.normal[texel * 3 + c] * 0.5f + 0.5f;
                }
                // Gutter texels are drawn at half brightness so the chart borders stay visible.
                const float scale = bake.state[texel] == LM::LightmapTexelState::Dilated ? 0.5f : 1.0f;
                px[2] = static_cast<uint8_t>(std::clamp(rgb[0] * scale, 0.0f, 1.0f) * 255.0f + 0.5f);
                px[1] = static_cast<uint8_t>(std::clamp(rgb[1] * scale, 0.0f, 1.0f) * 255.0f + 0.5f);
                px[0] = static_cast<uint8_t>(std::clamp(rgb[2] * scale, 0.0f, 1.0f) * 255.0f + 0.5f);
            }
            const std::wstring widePath(path.begin(), path.end());
            if (!Renderer::SavePngBgra8(widePath, bgra.data(), bake.width, bake.height))
                return "ERR could not write " + path;
            return "OK wrote " + path + " " + std::to_string(bake.width) + "x" + std::to_string(bake.height);
        }
    }

    void RegisterLightmapCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("lightmap", "selftest | scene [tpu= res= padding= dilate= model= iter= brute=] | status | png <path> [normal|chart] - L1: xatlas UV2 unwrap of the static meshes into one page + CPU texel position bake (nothing is lit or drawn yet); scene runs on a thread",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() == 1 && args[0] == "selftest")
                    return LM::RunLightmapSelfTest();

                if (!args.empty() && args[0] == "scene")
                    return StartSceneBuild(app, std::vector<std::string>(args.begin() + 1, args.end()));

                LightmapCommandState& state = State();
                if (args.size() == 1 && args[0] == "status") {
                    if (state.running) {
                        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - state.started).count();
                        std::ostringstream out;
                        out << std::fixed << std::setprecision(1) << "OK running elapsedSec=" << seconds;
                        return out.str();
                    }
                    std::lock_guard<std::mutex> lock(state.mutex);
                    if (!state.latest)
                        return "OK idle (no build yet)";
                    return Describe(*state.latest);
                }

                if ((args.size() == 2 || args.size() == 3) && args[0] == "png") {
                    const std::string mode = args.size() == 3 ? args[2] : "normal";
                    if (mode != "normal" && mode != "chart")
                        return "ERR mode must be normal or chart";
                    if (state.running)
                        return "ERR a lightmap build is running";
                    std::shared_ptr<LightmapSceneBuild> latest;
                    {
                        std::lock_guard<std::mutex> lock(state.mutex);
                        latest = state.latest;
                    }
                    if (!latest || !latest->ok)
                        return "ERR no finished lightmap build; run `lightmap scene` first";
                    return WritePng(*latest, args[1], mode);
                }

                return "ERR usage: lightmap selftest | scene [tpu= res= padding= dilate= model= iter= brute=] | status | png <path> [normal|chart]";
            });
    }
}
