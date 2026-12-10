#include "VoxelCloudCommand.h"
#include "Application/Tools/AppTools.h"
#include "Application/Internal/RendererAccess.h"
#include "ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Object/Camera.h"
import Sasami.Common;
#include "Renderer/Capture/PngWriter.h"
#include "Renderer/Clouds/GpuVoxelCloudMarcher.h"
#include "Renderer/Clouds/VoxelCloudField.h"
#include "Renderer/Clouds/VoxelCloudMarcher.h"
#include "Renderer/Clouds/VoxelCloudSelfTest.h"
#include "Renderer/Passes/Sky/VoxelCloudRenderPass.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Voxel/SceneVoxelization.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        using Application::Debug::FormatFloat;
        using Application::Debug::ParseFloat;
        using Clock = std::chrono::steady_clock;

        double MsSince(Clock::time_point start)
        {
            return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
        }

        struct VoxelCloudState
        {
            Renderer::Clouds::VoxelCloudFields fields;
            Renderer::Clouds::VoxelCloudNoise noise;
            Renderer::Clouds::VoxelCloudRenderSettings render;
            std::string source = "none";
            uint32_t noiseSize = 64;
            uint32_t noiseSeed = 1;
            float typeBottom = 0.3f;
            float typeTop = 1.0f;
            // Bumped whenever fields or noise change; the GPU pass re-uploads on a new value.
            uint64_t dataVersion = 0;
            // GPU twin (created by `gpu on` or compare). The renderer holds the pass too once it is in the graph.
            std::shared_ptr<Renderer::VoxelCloudRenderPass> pass;
            Renderer::Clouds::GpuVoxelCloudMarcher marcher;
            bool marcherReady = false;
        };

        VoxelCloudState& State()
        {
            static VoxelCloudState state;
            return state;
        }

        const std::vector<std::string> SETTING_KEYS = {
            "outset", "depth", "tile", "type", "density", "extinction", "albedo", "step", "skip", "sun",
            "intensity", "ambient", "powder", "exposure", "lightsteps", "octaves", "noise", "noiseseed" };

        std::string Status(const VoxelCloudState& s)
        {
            const Renderer::Clouds::VoxelCloudRenderSettings& r = s.render;
            std::ostringstream out;
            out << "OK source=" << s.source;
            if (!s.fields.Empty()) {
                out << " dims=" << s.fields.desc.dimX << "x" << s.fields.desc.dimY << "x" << s.fields.desc.dimZ
                    << " voxel=" << FormatFloat(s.fields.desc.voxelSize) << " occupied=" << s.fields.occupied;
            }
            out << " outset=" << FormatFloat(r.shape.outset) << " depth=" << FormatFloat(r.shape.profileDepth)
                << " tile=" << FormatFloat(r.shape.noiseTile) << " type=" << FormatFloat(r.shape.typeOverride)
                << " density=" << FormatFloat(r.shape.densityScale) << " extinction=" << FormatFloat(r.extinction)
                << " albedo=" << FormatFloat(r.albedo) << " step=" << FormatFloat(r.step)
                << " skip=" << (r.skip ? 1 : 0) << " sun=" << FormatFloat(r.sunDirection[0]) << ","
                << FormatFloat(r.sunDirection[1]) << "," << FormatFloat(r.sunDirection[2])
                << " intensity=" << FormatFloat(r.sunIntensity) << " ambient=" << FormatFloat(r.ambientIntensity)
                << " powder=" << FormatFloat(r.powder) << " exposure=" << FormatFloat(r.exposure)
                << " lightsteps=" << r.lightSteps << " octaves=" << r.scatterOctaves << " noise=" << s.noiseSize << " noiseseed=" << s.noiseSeed
                << " gpu=" << (s.pass && s.pass->IsEnabled() ? "on" : "off")
                << " gpuUploaded=" << (s.pass && s.pass->Volume().HasData() ? 1 : 0);
            return out.str();
        }

        // Applies key=value settings; on error nothing changes and the message is returned.
        std::optional<std::string> ApplySettings(VoxelCloudState& s, const std::map<std::string, std::string>& keys)
        {
            Renderer::Clouds::VoxelCloudRenderSettings r = s.render;
            uint32_t noiseSize = s.noiseSize;
            uint32_t noiseSeed = s.noiseSeed;
            for (const auto& [key, text] : keys) {
                if (key == "sun") {
                    float dir[3];
                    if (!Application::Debug::ParseFloat3(text, dir) || dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2] <= 0.0f) {
                        return std::string("ERR sun must be x,y,z (not zero)");
                    }
                    r.sunDirection[0] = dir[0];
                    r.sunDirection[1] = dir[1];
                    r.sunDirection[2] = dir[2];
                    continue;
                }
                const std::optional<float> v = ParseFloat(text);
                if (!v || !std::isfinite(*v)) {
                    return "ERR " + key + " must be a number";
                }
                const float value = *v;
                if (key == "type") {
                    if (value > 1.0f) {
                        return std::string("ERR type must be <= 1 (< 0 = per-voxel type)");
                    }
                    r.shape.typeOverride = value;
                    continue;
                }
                if (key == "outset") {
                    if (value < -8.0f || value > Renderer::Clouds::MAX_PROFILE_OUTSET) {
                        return "ERR outset must be in [-8, " + FormatFloat(Renderer::Clouds::MAX_PROFILE_OUTSET) + "]";
                    }
                    r.shape.outset = value;
                    continue;
                }
                if (value < 0.0f) {
                    return "ERR " + key + " must be >= 0";
                }
                if (key == "depth") {
                    r.shape.profileDepth = (std::max)(value, 0.01f);
                } else if (key == "tile") {
                    r.shape.noiseTile = (std::max)(value, 1.0f);
                } else if (key == "density") {
                    r.shape.densityScale = value;
                } else if (key == "extinction") {
                    r.extinction = value;
                } else if (key == "albedo") {
                    r.albedo = (std::min)(value, 1.0f);
                } else if (key == "step") {
                    if (value < 0.1f || value > 4.0f) {
                        return std::string("ERR step must be in [0.1, 4] voxels");
                    }
                    r.step = value;
                } else if (key == "skip") {
                    r.skip = value != 0.0f;
                } else if (key == "intensity") {
                    r.sunIntensity = value;
                } else if (key == "ambient") {
                    r.ambientIntensity = value;
                } else if (key == "powder") {
                    r.powder = (std::min)(value, 1.0f);
                } else if (key == "exposure") {
                    r.exposure = value;
                } else if (key == "lightsteps") {
                    r.lightSteps = (std::min)(static_cast<uint32_t>(value + 0.5f), 12u);
                } else if (key == "octaves") {
                    const uint32_t octaves = static_cast<uint32_t>(value + 0.5f);
                    if (octaves < 1 || octaves > 8) {
                        return std::string("ERR octaves must be in [1, 8]");
                    }
                    r.scatterOctaves = octaves;
                } else if (key == "noise") {
                    const uint32_t size = static_cast<uint32_t>(value + 0.5f);
                    if (size < 8 || size > 128) {
                        return std::string("ERR noise must be in [8, 128] texels");
                    }
                    noiseSize = size;
                } else if (key == "noiseseed") {
                    noiseSeed = static_cast<uint32_t>(value + 0.5f);
                }
            }
            s.render = r;
            if (noiseSize != s.noiseSize || noiseSeed != s.noiseSeed) {
                s.noiseSize = noiseSize;
                s.noiseSeed = noiseSeed;
                s.noise = Renderer::Clouds::VoxelCloudNoise{};   // rebaked by the next render
                ++s.dataVersion;
            }
            return std::nullopt;
        }

        std::string BuildSynthetic(VoxelCloudState& s, const std::vector<std::string>& args)
        {
            constexpr const char* USAGE =
                "ERR usage: cloud.voxel synth [res=16..192] [puffs=1..64] [seed=N] [voxel=m] [at=x,y,z] "
                "[typebottom=0..1] [typetop=0..1]";
            std::map<std::string, std::string> keys;
            if (!Application::Debug::ParseKeyValues(args, { "res", "puffs", "seed", "voxel", "at", "typebottom", "typetop" },
                                            keys)) {
                return USAGE;
            }
            Renderer::Clouds::SyntheticCumulusSettings synth;
            float typeBottom = s.typeBottom;
            float typeTop = s.typeTop;
            for (const auto& [key, text] : keys) {
                if (key == "at") {
                    if (!Application::Debug::ParseFloat3(text, synth.baseCentre)) {
                        return USAGE;
                    }
                    continue;
                }
                const std::optional<float> v = ParseFloat(text);
                if (!v || !std::isfinite(*v)) {
                    return USAGE;
                }
                if (key == "res") {
                    if (*v < 16.0f || *v > 192.0f) {
                        return USAGE;
                    }
                    synth.res = static_cast<uint32_t>(*v + 0.5f);
                } else if (key == "puffs") {
                    if (*v < 1.0f || *v > 64.0f) {
                        return USAGE;
                    }
                    synth.puffs = static_cast<uint32_t>(*v + 0.5f);
                } else if (key == "seed") {
                    if (*v < 0.0f) {
                        return USAGE;
                    }
                    synth.seed = static_cast<uint32_t>(*v + 0.5f);
                } else if (key == "voxel") {
                    if (*v <= 0.0f) {
                        return USAGE;
                    }
                    synth.voxelSize = *v;
                } else if (key == "typebottom" || key == "typetop") {
                    if (*v < 0.0f || *v > 1.0f) {
                        return USAGE;
                    }
                    (key == "typebottom" ? typeBottom : typeTop) = *v;
                }
            }
            const Clock::time_point start = Clock::now();
            Renderer::Voxel::OccupancyBitGrid occupancy;
            Renderer::Voxel::VoxelGridDesc desc;
            uint32_t baseRow = 0;
            if (!Renderer::Clouds::BuildSyntheticCumulus(synth, occupancy, desc, baseRow)) {
                return "ERR synthetic cloud is empty";
            }
            const double shapeMs = MsSince(start);
            const Clock::time_point fieldStart = Clock::now();
            Renderer::Clouds::BuildVoxelCloudFields(occupancy, desc, typeBottom, typeTop, s.fields);
            ++s.dataVersion;
            s.typeBottom = typeBottom;
            s.typeTop = typeTop;
            s.source = "synth";
            return Status(s) + " shapeMs=" + FormatFloat(static_cast<float>(shapeMs)) +
                   " fieldMs=" + FormatFloat(static_cast<float>(MsSince(fieldStart)));
        }

        std::string BuildFromScene(Application::ApplicationCore& app, VoxelCloudState& s, const std::vector<std::string>& args)
        {
            constexpr const char* USAGE = "ERR usage: cloud.voxel scene [typebottom=0..1] [typetop=0..1]";
            std::map<std::string, std::string> keys;
            if (!Application::Debug::ParseKeyValues(args, { "typebottom", "typetop" }, keys)) {
                return USAGE;
            }
            float typeBottom = s.typeBottom;
            float typeTop = s.typeTop;
            for (const auto& [key, text] : keys) {
                const std::optional<float> v = ParseFloat(text);
                if (!v || *v < 0.0f || *v > 1.0f) {
                    return USAGE;
                }
                (key == "typebottom" ? typeBottom : typeTop) = *v;
            }
            const Renderer::Voxel::SceneVoxelization& vox = Internal::RendererAccess::GetSceneVoxelization(app);
            if (!vox.HasResult()) {
                return "ERR no voxel.scene result (run voxel.scene first)";
            }
            const Clock::time_point start = Clock::now();
            Renderer::Clouds::BuildVoxelCloudFields(vox.Grid(), vox.Desc(), typeBottom, typeTop, s.fields);
            ++s.dataVersion;
            s.typeBottom = typeBottom;
            s.typeTop = typeTop;
            s.source = "scene";
            return Status(s) + " fieldMs=" + FormatFloat(static_cast<float>(MsSince(start)));
        }

        // Size, camera and key=value settings shared by render and compare.
        struct ImageRequest
        {
            uint32_t width = 480;
            uint32_t height = 270;
            bool useCamera = false;
            Renderer::Voxel::SdfTraceCamera camera;
            double noiseMs = 0.0;
        };

        // args = <path> [width height] [view=frame|camera] [key=value...]. Returns an error, or nullopt.
        std::optional<std::string> PrepareImage(Application::ApplicationCore& app, VoxelCloudState& s,
                                                const std::vector<std::string>& args, const char* usage,
                                                ImageRequest& out)
        {
            if (args.empty()) {
                return std::string(usage);
            }
            if (s.fields.Empty()) {
                return std::string("ERR no cloud (run cloud.voxel synth or cloud.voxel scene first)");
            }
            size_t next = 1;
            if (args.size() >= 3 && args[1].find('=') == std::string::npos) {
                const auto w = Application::Debug::ParseUintInRange(args[1], 16, 1920);
                const auto h = Application::Debug::ParseUintInRange(args[2], 16, 1080);
                if (!w || !h) {
                    return std::string(usage);
                }
                out.width = *w;
                out.height = *h;
                next = 3;
            }
            std::vector<std::string> rest(args.begin() + static_cast<std::ptrdiff_t>(next), args.end());
            std::vector<std::string> allowed = SETTING_KEYS;
            allowed.push_back("view");
            std::map<std::string, std::string> keys;
            if (!Application::Debug::ParseKeyValues(rest, allowed, keys)) {
                return std::string(usage);
            }
            if (auto it = keys.find("view"); it != keys.end()) {
                if (it->second != "frame" && it->second != "camera") {
                    return std::string(usage);
                }
                out.useCamera = it->second == "camera";
                keys.erase(it);
            }
            if (const std::optional<std::string> error = ApplySettings(s, keys)) {
                return error;
            }

            if (s.noise.size != s.noiseSize) {
                s.noise = Renderer::Clouds::BakeVoxelCloudNoise(s.noiseSize, s.noiseSeed);
                out.noiseMs = s.noise.bakeMs;
                ++s.dataVersion;
            }

            out.camera = Renderer::Clouds::FrameVoxelCloudCamera(
                Renderer::Clouds::OccupiedBoundsDesc(
                    s.fields, static_cast<uint32_t>(std::ceil((std::max)(s.render.shape.outset, 0.0f))) + 1u),
                float(out.width) / float(out.height));
            if (out.useCamera) {
                Camera* view = app.GetViewCamera();
                if (!view) {
                    return std::string("ERR no active camera");
                }
                const Renderer::Graphics::RenderCameraProxy proxy =
                    view->BuildRenderCameraProxy(static_cast<float>(out.width), static_cast<float>(out.height));
                for (int i = 0; i < 3; ++i) {
                    out.camera.position[i] = proxy.cameraPosition[i];
                    out.camera.right[i] = proxy.cameraRight[i];
                    out.camera.up[i] = proxy.cameraUp[i];
                    out.camera.forward[i] = proxy.cameraForward[i];
                }
                Common::Math::PerspectiveTanHalfFov(proxy.projection, out.camera.tanHalfFovX, out.camera.tanHalfFovY);
            }
            return std::nullopt;
        }

        std::string RenderPng(Application::ApplicationCore& app, VoxelCloudState& s, const std::vector<std::string>& args)
        {
            ImageRequest request;
            if (const std::optional<std::string> error = PrepareImage(
                    app, s, args,
                    "ERR usage: cloud.voxel render <path.png> [width height] [view=frame|camera] [key=value...]",
                    request)) {
                return *error;
            }
            const Clock::time_point start = Clock::now();
            std::vector<uint8_t> pixels;
            Renderer::Clouds::VoxelCloudImageStats stats;
            Renderer::Clouds::RenderVoxelCloudImage(s.fields, s.noise, s.render, request.camera, request.width,
                                                    request.height, pixels, stats);
            const double marchMs = MsSince(start);
            if (!Renderer::SavePngBgra8(std::filesystem::path(args[0]).wstring(), pixels.data(), request.width,
                                        request.height)) {
                return "ERR could not write " + args[0];
            }
            std::ostringstream out;
            out << "OK " << request.width << "x" << request.height
                << " view=" << (request.useCamera ? "camera" : "frame")
                << " covered=" << stats.coveredPixels << " raysInBox=" << stats.raysInBox
                << " lattice=" << stats.latticePoints << " skipped=" << stats.skippedPoints
                << " densitySamples=" << stats.densitySamples << " lightSamples=" << stats.lightSamples
                << " marchMs=" << FormatFloat(static_cast<float>(marchMs))
                << " noiseMs=" << FormatFloat(static_cast<float>(request.noiseMs));
            return out.str();
        }

        // Creates the GPU pass on first use and brings its textures and settings up to date.
        std::optional<std::string> EnsurePass(Application::ApplicationCore& app, VoxelCloudState& s)
        {
            std::string error;
            if (!s.pass) {
                Renderer::Runtime::RenderEngine& renderer = Internal::RendererAccess::Get(app);
                Renderer::IRHIDevice* device = renderer.GetRhiDevice();
                if (!device) {
                    return std::string("ERR no RHI device");
                }
                auto pass = std::make_shared<Renderer::VoxelCloudRenderPass>();
                if (!pass->Initialize(*device, renderer.GetSrvAllocator(), error)) {
                    return "ERR " + error;
                }
                s.pass = pass;
            }
            if (s.noise.size != s.noiseSize) {
                s.noise = Renderer::Clouds::BakeVoxelCloudNoise(s.noiseSize, s.noiseSeed);
                ++s.dataVersion;
            }
            s.pass->SetSettings(s.render);
            if (!s.pass->SetCloud(s.fields, s.noise, s.dataVersion, error)) {
                return "ERR " + error;
            }
            return std::nullopt;
        }

        // After set / synth / scene / render: keeps an existing GPU pass in step. Runs even when the command
        // failed, because render applies its k=v settings before it can fail. Appends a warning on failure.
        std::string SyncGpu(Application::ApplicationCore& app, VoxelCloudState& s, std::string reply)
        {
            if (s.pass && !s.fields.Empty()) {
                if (const std::optional<std::string> error = EnsurePass(app, s)) {
                    reply += " gpuSync=" + *error;
                }
            }
            return reply;
        }

        std::string GpuOnOff(Application::ApplicationCore& app, VoxelCloudState& s, const std::vector<std::string>& args)
        {
            if (args.size() != 1 || (args[0] != "on" && args[0] != "off")) {
                return "ERR usage: cloud.voxel gpu on|off";
            }
            if (args[0] == "off") {
                if (s.pass) {
                    s.pass->SetEnabled(false);
                }
                return Status(s);
            }
            if (s.fields.Empty()) {
                return "ERR no cloud (run cloud.voxel synth or cloud.voxel scene first)";
            }
            if (const std::optional<std::string> error = EnsurePass(app, s)) {
                return *error;
            }
            const std::vector<std::string> tags = app.GetRenderPassTags();
            bool inGraph = std::find(tags.begin(), tags.end(), "VoxelCloud") != tags.end();
            if (!inGraph) {
                // After the other volumes that blend over SceneColor; the earlier tags are fallbacks for apps
                // without them.
                for (const char* after : { "ParticleVolume", "SmokeVolume", "FluidSurface", "Skybox", "Lighting" }) {
                    if (std::find(tags.begin(), tags.end(), after) != tags.end() && app.AddRenderPassAfter(after, s.pass)) {
                        inGraph = true;
                        break;
                    }
                }
                if (!inGraph) {
                    inGraph = app.AddRenderPass(s.pass);
                }
            }
            if (!inGraph) {
                return "ERR could not add the VoxelCloud pass to the render graph";
            }
            s.pass->SetEnabled(true);
            return Status(s) + " inGraph=1";
        }

        std::string Compare(Application::ApplicationCore& app, VoxelCloudState& s, const std::vector<std::string>& args)
        {
            ImageRequest request;
            request.width = 320;   // CPU + GPU + three PNGs stay well under the 5 s command timeout
            request.height = 180;
            if (const std::optional<std::string> error = PrepareImage(
                    app, s, args,
                    "ERR usage: cloud.voxel compare <prefix> [width height] [view=frame|camera] [key=value...]",
                    request)) {
                return *error;
            }
            if (const std::optional<std::string> error = EnsurePass(app, s)) {
                return *error;
            }
            std::string error;
            if (!s.marcherReady) {
                Renderer::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();
                if (!device || !s.marcher.Initialize(*device, error)) {
                    return "ERR " + (device ? error : std::string("no RHI device"));
                }
                s.marcherReady = true;
            }
            const uint32_t w = request.width;
            const uint32_t h = request.height;
            const size_t count = size_t(w) * h;

            Clock::time_point start = Clock::now();
            std::vector<uint8_t> cpuPixels;
            std::vector<float> cpuT;
            Renderer::Clouds::VoxelCloudImageStats stats;
            Renderer::Clouds::RenderVoxelCloudImage(s.fields, s.noise, s.render, request.camera, w, h, cpuPixels, stats,
                                                    &cpuT);
            const double cpuMs = MsSince(start);

            start = Clock::now();
            std::vector<float> gpuRgbT;
            if (!s.marcher.March(s.pass->Volume(), s.render, request.camera, w, h, gpuRgbT, error)) {
                return "ERR " + error;
            }
            const double gpuMs = MsSince(start);
            std::vector<uint8_t> gpuPixels;
            Renderer::Clouds::ComposeVoxelCloudImage(s.render, request.camera, w, h, gpuRgbT, gpuPixels);

            // Per-channel |cpu - gpu| on the 8-bit images (alpha ignored), and the transmittance difference.
            std::vector<uint8_t> diffPixels(count * 4, 255);
            uint64_t sumAbs = 0;
            int maxAbs = 0;
            uint64_t pixelsOver8 = 0;
            double sumT = 0.0;
            float maxT = 0.0f;
            uint64_t gpuCovered = 0;
            for (size_t i = 0; i < count; ++i) {
                int pixelMax = 0;
                for (int c = 0; c < 3; ++c) {
                    const int d = std::abs(int(cpuPixels[i * 4 + c]) - int(gpuPixels[i * 4 + c]));
                    sumAbs += uint64_t(d);
                    pixelMax = (std::max)(pixelMax, d);
                    diffPixels[i * 4 + c] = static_cast<uint8_t>((std::min)(d * 4, 255));
                }
                maxAbs = (std::max)(maxAbs, pixelMax);
                pixelsOver8 += pixelMax > 8 ? 1 : 0;
                const float gpuT = gpuRgbT[i * 4 + 3];
                const float dt = std::fabs(cpuT[i] - gpuT);
                sumT += dt;
                maxT = (std::max)(maxT, dt);
                gpuCovered += gpuT < 0.99f ? 1 : 0;   // same threshold as VoxelCloudImageStats::coveredPixels
            }

            const std::string& prefix = args[0];
            const std::pair<const char*, const std::vector<uint8_t>*> outputs[] = {
                { "_cpu.png", &cpuPixels }, { "_gpu.png", &gpuPixels }, { "_diff.png", &diffPixels } };
            for (const auto& [suffix, pixels] : outputs) {
                const std::string path = prefix + suffix;
                if (!Renderer::SavePngBgra8(std::filesystem::path(path).wstring(), pixels->data(), w, h)) {
                    return "ERR could not write " + path;
                }
            }
            std::ostringstream out;
            out << "OK " << w << "x" << h << " view=" << (request.useCamera ? "camera" : "frame")
                << " meanAbs=" << FormatFloat(static_cast<float>(double(sumAbs) / double(count * 3)))
                << " maxAbs=" << maxAbs << " pixelsOver8=" << pixelsOver8
                << " tMeanDiff=" << FormatFloat(static_cast<float>(sumT / double(count)))
                << " tMaxDiff=" << FormatFloat(maxT)
                << " cpuCovered=" << stats.coveredPixels << " gpuCovered=" << gpuCovered
                << " cpuMs=" << FormatFloat(static_cast<float>(cpuMs))
                << " gpuMs=" << FormatFloat(static_cast<float>(gpuMs))
                << " noiseMs=" << FormatFloat(static_cast<float>(request.noiseMs));
            return out.str();
        }
    }

    void RegisterVoxelCloudCommand(Application::ApplicationCore& app)
    {
        Application::Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
        if (!registry) {
            return;
        }
        registry->Register("cloud.voxel",
            "selftest | synth [res= puffs= seed= voxel= at=x,y,z typebottom= typetop=] | scene [typebottom= typetop=] | "
            "set key=value... | render <png> [w h] [view=frame|camera] [key=value...] | gpu on|off | "
            "compare <prefix> [w h] [view=frame|camera] [key=value...] | status - Nubis^3-style voxel cloud: CPU "
            "reference, GPU pass in the frame (D3D12) and CPU/GPU difference (keys: outset depth tile type density "
            "extinction albedo step skip sun intensity ambient powder exposure lightsteps octaves noise noiseseed)",
            [&app](const std::vector<std::string>& args) -> std::string {
                VoxelCloudState& s = State();
                if (args.empty() || args[0] == "status") {
                    return Status(s);
                }
                const std::vector<std::string> rest(args.begin() + 1, args.end());
                if (args[0] == "selftest") {
                    std::string report;
                    Renderer::Clouds::RunVoxelCloudSelfTest(report);
                    return report;
                }
                if (args[0] == "synth") {
                    return SyncGpu(app, s, BuildSynthetic(s, rest));
                }
                if (args[0] == "scene") {
                    return SyncGpu(app, s, BuildFromScene(app, s, rest));
                }
                if (args[0] == "set") {
                    std::map<std::string, std::string> keys;
                    if (rest.empty() || !Application::Debug::ParseKeyValues(rest, SETTING_KEYS, keys)) {
                        return "ERR usage: cloud.voxel set key=value...";
                    }
                    if (const std::optional<std::string> error = ApplySettings(s, keys)) {
                        return *error;
                    }
                    return SyncGpu(app, s, Status(s));
                }
                if (args[0] == "render") {
                    return SyncGpu(app, s, RenderPng(app, s, rest));
                }
                if (args[0] == "gpu") {
                    return GpuOnOff(app, s, rest);
                }
                if (args[0] == "compare") {
                    return Compare(app, s, rest);
                }
                return "ERR usage: cloud.voxel selftest | synth | scene | set | render <png> | gpu on|off | "
                       "compare <prefix> | status";
            });
    }

    void ShutdownVoxelCloudCommand()
    {
        VoxelCloudState& s = State();
        if (s.pass) {
            s.pass->Shutdown();
        }
    }
}
