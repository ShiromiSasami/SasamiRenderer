#include "VoxelCloudCommand.h"
#include "Application/Tools/AppTools.h"
#include "Application/Internal/RendererAccess.h"
#include "ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Object/Camera.h"
#include "Common/Math/ViewProjection.h"
#include "Renderer/Capture/PngWriter.h"
#include "Renderer/Clouds/VoxelCloudField.h"
#include "Renderer/Clouds/VoxelCloudMarcher.h"
#include "Renderer/Clouds/VoxelCloudSelfTest.h"
#include "Renderer/Voxel/SceneVoxelization.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::Application::Debug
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
                << " lightsteps=" << r.lightSteps << " octaves=" << r.scatterOctaves << " noise=" << s.noiseSize << " noiseseed=" << s.noiseSeed;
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
            s.typeBottom = typeBottom;
            s.typeTop = typeTop;
            s.source = "scene";
            return Status(s) + " fieldMs=" + FormatFloat(static_cast<float>(MsSince(start)));
        }

        std::string RenderPng(Application::ApplicationCore& app, VoxelCloudState& s, const std::vector<std::string>& args)
        {
            constexpr const char* USAGE =
                "ERR usage: cloud.voxel render <path.png> [width height] [view=frame|camera] [key=value...]";
            if (args.empty()) {
                return USAGE;
            }
            if (s.fields.Empty()) {
                return "ERR no cloud (run cloud.voxel synth or cloud.voxel scene first)";
            }
            size_t next = 1;
            uint32_t width = 480;
            uint32_t height = 270;
            if (args.size() >= 3 && args[1].find('=') == std::string::npos) {
                const auto w = Application::Debug::ParseUintInRange(args[1], 16, 1920);
                const auto h = Application::Debug::ParseUintInRange(args[2], 16, 1080);
                if (!w || !h) {
                    return USAGE;
                }
                width = *w;
                height = *h;
                next = 3;
            }
            std::vector<std::string> rest(args.begin() + static_cast<std::ptrdiff_t>(next), args.end());
            std::vector<std::string> allowed = SETTING_KEYS;
            allowed.push_back("view");
            std::map<std::string, std::string> keys;
            if (!Application::Debug::ParseKeyValues(rest, allowed, keys)) {
                return USAGE;
            }
            bool useCamera = false;
            if (auto it = keys.find("view"); it != keys.end()) {
                if (it->second != "frame" && it->second != "camera") {
                    return USAGE;
                }
                useCamera = it->second == "camera";
                keys.erase(it);
            }
            if (const std::optional<std::string> error = ApplySettings(s, keys)) {
                return *error;
            }

            double noiseMs = 0.0;
            if (s.noise.size != s.noiseSize) {
                s.noise = Renderer::Clouds::BakeVoxelCloudNoise(s.noiseSize, s.noiseSeed);
                noiseMs = s.noise.bakeMs;
            }

            Renderer::Voxel::SdfTraceCamera camera =
                Renderer::Clouds::FrameVoxelCloudCamera(
                    Renderer::Clouds::OccupiedBoundsDesc(
                        s.fields, static_cast<uint32_t>(std::ceil((std::max)(s.render.shape.outset, 0.0f))) + 1u),
                    float(width) / float(height));
            if (useCamera) {
                Camera* view = app.GetViewCamera();
                if (!view) {
                    return "ERR no active camera";
                }
                const Common::Graphics::RenderCameraProxy proxy =
                    view->BuildRenderCameraProxy(static_cast<float>(width), static_cast<float>(height));
                for (int i = 0; i < 3; ++i) {
                    camera.position[i] = proxy.cameraPosition[i];
                    camera.right[i] = proxy.cameraRight[i];
                    camera.up[i] = proxy.cameraUp[i];
                    camera.forward[i] = proxy.cameraForward[i];
                }
                Common::Math::PerspectiveTanHalfFov(proxy.projection, camera.tanHalfFovX, camera.tanHalfFovY);
            }

            const Clock::time_point start = Clock::now();
            std::vector<uint8_t> pixels;
            Renderer::Clouds::VoxelCloudImageStats stats;
            Renderer::Clouds::RenderVoxelCloudImage(s.fields, s.noise, s.render, camera, width, height, pixels, stats);
            const double marchMs = MsSince(start);
            if (!Renderer::SavePngBgra8(std::filesystem::path(args[0]).wstring(), pixels.data(), width, height)) {
                return "ERR could not write " + args[0];
            }
            std::ostringstream out;
            out << "OK " << width << "x" << height << " view=" << (useCamera ? "camera" : "frame")
                << " covered=" << stats.coveredPixels << " raysInBox=" << stats.raysInBox
                << " lattice=" << stats.latticePoints << " skipped=" << stats.skippedPoints
                << " densitySamples=" << stats.densitySamples << " lightSamples=" << stats.lightSamples
                << " marchMs=" << FormatFloat(static_cast<float>(marchMs))
                << " noiseMs=" << FormatFloat(static_cast<float>(noiseMs));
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
            "set key=value... | render <png> [w h] [view=frame|camera] [key=value...] | status - Nubis^3-style voxel "
            "cloud CPU reference (keys: outset depth tile type density extinction albedo step skip sun intensity "
            "ambient powder exposure lightsteps noise noiseseed)",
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
                    return BuildSynthetic(s, rest);
                }
                if (args[0] == "scene") {
                    return BuildFromScene(app, s, rest);
                }
                if (args[0] == "set") {
                    std::map<std::string, std::string> keys;
                    if (rest.empty() || !Application::Debug::ParseKeyValues(rest, SETTING_KEYS, keys)) {
                        return "ERR usage: cloud.voxel set key=value...";
                    }
                    if (const std::optional<std::string> error = ApplySettings(s, keys)) {
                        return *error;
                    }
                    return Status(s);
                }
                if (args[0] == "render") {
                    return RenderPng(app, s, rest);
                }
                return "ERR usage: cloud.voxel selftest | synth | scene | set | render <png> | status";
            });
    }
}
