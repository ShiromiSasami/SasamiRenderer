#include "Application/Debug/RemoteControl/DebugRenderCommands.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/ApplicationCore.h"
#include "Application/Loader/MeshTriangleStats.h"
#include "Application/Loader/MeshVertexCacheOptimizer.h"
#include "Application/Loader/StaticMeshCache.h"
#include "Application/Object/Camera.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Clouds/CloudNoiseBaker.h"
#include "Renderer/Passes/Sky/VolumetricCloudRenderPass.h"
#include "Renderer/Passes/Lighting/VolumetricFogRenderPass.h"
#include "Renderer/Passes/Sky/AerialPerspectiveRenderPass.h"
#include "Renderer/RHI/RhiComputeSelfTest.h"
#include "Renderer/RHI/RhiGpuHang.h"
#include "Renderer/VirtualShadow/VirtualShadowSelfTest.h"
import Sasami.Common;
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <map>
#include <sstream>
#include <optional>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        // Names mirror RendererEnums::GBufferDebugView (Source/Renderer/Settings/RendererEnums.h).
        // Index order is authoritative there; this table exists only so the command can be driven by
        // name instead of a magic number.
        const char* const kGBufferViewNames[] = {
            "FinalLit", "Albedo", "Normal", "Roughness", "Metallic", "AmbientOcclusion",
            "Shadow", "Emissive", "RuntimeAmbientOcclusionRaw", "RuntimeAmbientOcclusionFiltered",
            "DirectionalLightDirection", "DirectionalLightNdotL", "ReflectionRadiance",
            "ReflectionAlpha", "SwrtReflectionHitDistance", "SwrtReflectionComposite",
            "ShadowCascadeIndex",
            "IndirectDiffuse",
            "IndirectSpecular",
            "DirectLighting",
            "IndirectIrradiance",
            "IndirectTotal",
            "SpecularWorkflow",
            "ShadingModel",
        };
        constexpr size_t kGBufferViewCount = sizeof(kGBufferViewNames) / sizeof(kGBufferViewNames[0]);

        // Case-insensitive name lookup; returns -1 when not found.
        int FindGBufferViewByName(const std::string& name)
        {
            const std::string lowerName = ToLower(name);
            for (size_t i = 0; i < kGBufferViewCount; ++i) {
                if (ToLower(kGBufferViewNames[i]) == lowerName) {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }

        // "3 (Roughness)" or "7 (out of range)" if unknown.
        std::string GBufferViewLabel(int index)
        {
            if (index < 0 || static_cast<size_t>(index) >= kGBufferViewCount) {
                return std::to_string(index) + " (out of range)";
            }
            return std::to_string(index) + " (" + kGBufferViewNames[index] + ")";
        }

        // render.fog haze ...: FG-2 wind haze (WindHazeField). The setters clamp; the reply reads them back.
        std::string RunFogHazeCommand(RenderEngine& renderer, const std::vector<std::string>& args)
        {
            Renderer::Settings::WindHazeSettings haze = renderer.GetWindHazeSettings();
            std::vector<std::string> keyValues;
            for (const std::string& arg : args) {
                if (arg == "status") {
                    continue;
                }
                if (const auto onOff = ParseOnOff(arg)) {
                    haze.enabled = *onOff;
                } else {
                    keyValues.push_back(arg);
                }
            }
            std::map<std::string, std::string> kv;
            if (!ParseKeyValues(keyValues, { "density", "rate", "tau", "noise", "height", "base", "cell", "res", "layers" }, kv)) {
                return "ERR unknown argument";
            }
            for (const auto& [key, text] : kv) {
                const auto value = ParseFloat(text);
                if (!value || !std::isfinite(*value)) {
                    return "ERR " + key + "= needs a number";
                }
                if ((key == "res" || key == "layers") && (*value < 1.0f || *value != std::floor(*value))) {
                    return "ERR " + key + "= needs a positive integer";
                }
                if (key == "density") haze.density = *value;
                else if (key == "rate") haze.rate = *value;
                else if (key == "tau") haze.tau = *value;
                else if (key == "noise") haze.noise = *value;
                else if (key == "height") haze.height = *value;
                else if (key == "base") haze.base = *value;
                else if (key == "cell") haze.cell = *value;
                else if (key == "res") haze.res = static_cast<uint32_t>((std::min)(*value, 4096.0f));
                else if (key == "layers") haze.layers = static_cast<uint32_t>((std::min)(*value, 4096.0f));
            }
            renderer.SetWindHazeSettings(haze);
            const Renderer::Settings::WindHazeSettings& s = renderer.GetWindHazeSettings();
            const Renderer::Settings::WindHazeStats stats = renderer.GetWindHazeStats();
            std::string out = std::string("OK haze=") + (s.enabled ? "1" : "0")
                + " active=" + (renderer.IsWindHazeActive() ? "1" : "0")
                + " fog=" + (renderer.GetVolumetricFogSettings().enabled ? "1" : "0")
                + " cells=" + std::to_string(stats.countX) + "x" + std::to_string(stats.countY) + "x" + std::to_string(stats.countZ)
                + " steps=" + std::to_string(stats.steps)
                + " origin=" + FormatFloat(stats.origin[0]) + "," + FormatFloat(stats.origin[1]) + "," + FormatFloat(stats.origin[2])
                + " density=" + FormatFloat(s.density) + " rate=" + FormatFloat(s.rate) + " tau=" + FormatFloat(s.tau)
                + " noise=" + FormatFloat(s.noise) + " height=" + FormatFloat(s.height) + " base=" + FormatFloat(s.base)
                + " cell=" + FormatFloat(s.cell) + " res=" + std::to_string(s.res) + " layers=" + std::to_string(s.layers);
            const std::string& error = renderer.GetWindHazeError();
            if (!error.empty()) {
                out += " error=\"" + error + "\"";
            }
            return out;
        }
    }

    // Every setter below reports the value it reads back from ApplicationCore rather than the
    // value the caller requested, because a couple of these setters (notably the GBuffer debug
    // view) silently clamp or reject the request depending on unrelated renderer state. Reporting
    // the read-back keeps the remote caller from believing a rejected change actually applied.
    void RegisterRenderCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("render.get", "current render state (gbuffer view, exposure, IBL, AO mode, render path)",
            [&app](const std::vector<std::string>&) -> std::string {
                return "OK gbufferView=" + GBufferViewLabel(app.GetGBufferDebugViewIndex())
                     + " exposure=" + FormatFloat(app.GetExposure())
                     + " iblIntensity=" + FormatFloat(app.GetIblIntensity())
                     + " aoMode=" + std::to_string(app.GetAmbientOcclusionModeIndex())
                     // ORed with aoMode on the native path, so aoMode alone does not say whether
                     // the screen-space pass is running.
                     + " runtimeAo=" + (app.GetRuntimeAOEnabled() ? "1" : "0")
                     + " renderPath=" + std::to_string(app.GetRenderPathModeIndex())
                     // Load-time only, so it cannot be set from here -- reported because an A/B
                     // that silently failed to pass the environment variable through would
                     // otherwise look exactly like "the optimization made no difference".
                     + " vertexCacheOpt=" + (IsVertexCacheOptimizationEnabled() ? "1" : "0");
            });

        // One compute kernel through the RHI on the current backend, compared with the CPU. Run it
        // in each backend config to check descriptor-table buffer binding (RhiComputeShaderSource.h).
        registry.Register("rhi.compute", "selftest - run one compute kernel through the RHI on the current backend and compare with the CPU (blocks until GPU idle)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() != 1 || args[0] != "selftest") {
                    return "ERR usage: rhi.compute selftest";
                }
                IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();
                if (!device) {
                    return "ERR no RHI device";
                }
                return RHI::RunRhiComputeSelfTest(*device);
            });

#if defined(_DEBUG)
        // Raises a TDR on purpose to check the DirectX Dump File path (GpuDumpFile.h). Debug builds only, so a
        // stray call cannot take down a Release run.
        registry.Register("gpu.hang", "confirm - DX12: submit a compute kernel that outlives the TDR limit (device is removed; Debug builds only)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() != 1 || args[0] != "confirm") {
                    return "ERR usage: gpu.hang confirm";
                }
                IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();
                if (!device) {
                    return "ERR no RHI device";
                }
                return RHI::SubmitRhiGpuHang(*device);
            });
#endif

        // Answers "are the shadow pass's triangles smaller than a shadow-map texel?", the last
        // untested explanation for its 241 Mtri/s. Requires SASAMI_TRIANGLE_STATS=1 at launch
        // because the areas are gathered while meshes are loaded.
        registry.Register("render.trianglestats", "world-space triangle area distribution of the loaded static geometry",
            [](const std::vector<std::string>&) -> std::string {
                // Texel footprints for a 4096 shadow map covering roughly 20m / 55m / 219m --
                // the near, middle and far cascade extents at the scene's current settings.
                // A triangle below one of these covers less than a texel in that cascade.
                const std::vector<float> texelAreas = {
                    (20.0f / 4096.0f) * (20.0f / 4096.0f),
                    (55.0f / 4096.0f) * (55.0f / 4096.0f),
                    (219.0f / 4096.0f) * (219.0f / 4096.0f),
                };
                return FormatTriangleAreaReport(texelAreas);
            });

        // Phase 1 of the virtual-geometry plan: DAG build only, nothing renders from it yet.
        registry.Register("render.dagstats", "build (cached) and report the virtual-geometry cluster DAG statistics of the submitted static meshes",
            [&app](const std::vector<std::string>&) -> std::string {
                return Internal::RendererAccess::Get(app).GetSceneSubmitter()
                    .EnsureClusterDagsBuilt(StaticMeshCache::GetCacheDirectory() / "dag")
                    .FormatReport();
            });

        // Independent of render.meshshader: this picks the pipeline for the vertex-shader draws
        // (skinned meshes always, static opaque whenever the cluster path is off).
        // 2 = the same Phong tessellation on amplification / mesh shaders for the opaque GBuffer draw
        // (ClusterDrawSubmitter::DrawPhongTessellation); everything else stays on HS/DS as with 1.
        registry.Register("render.tessellation", "<0|1|2> - enable the tessellation pipeline for the vertex-shader draws, 2 = opaque GBuffer on AS/MS (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const auto report = [&renderer]() {
                    const char* mode = !renderer.GetUseTessellation() ? "0"
                                     : renderer.GetTessellationMeshShader() ? "2" : "1";
                    return std::string("OK tessellation=") + mode;
                };
                if (args.empty()) {
                    return report();
                }
                const auto value = ParseInt(args[0]);
                if (!value || *value < 0 || *value > 2) {
                    return "ERR usage: render.tessellation <0|1|2>";
                }
                renderer.SetUseTessellation(*value != 0);
                renderer.SetTessellationMeshShader(*value == 2);
                return report();
            });

        registry.Register("render.meshshader", "<0|1> - draw static opaque geometry through the virtual-geometry cluster path (AS LOD selection + mesh shader); no argument: report current",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return std::string("OK meshShader=") + (renderer.GetUseMeshShader() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.meshshader <0|1>";
                }
                renderer.SetUseMeshShader(*value != 0);
                return std::string("OK meshShader=") + (renderer.GetUseMeshShader() ? "1" : "0");
            });

        // Separate from render.lodthreshold: shadow views run the ortho LOD mode, so this budget is
        // in shadow-map texels. Shadows are PCF-filtered and low-frequency, so a coarser cut here buys
        // most of the frame time back without touching the primary view.
        registry.Register("render.clusterdebug", "<0|1|2> - virtual-geometry debug colouring: 0 off, 1 by cluster, 2 by group (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK clusterDebug=" + std::to_string(renderer.GetClusterDebugMode());
                }
                const auto value = ParseInt(args[0]);
                if (!value || *value < 0 || *value > 2) {
                    return "ERR usage: render.clusterdebug <0|1|2>";
                }
                renderer.SetClusterDebugMode(static_cast<uint32_t>(*value));
                return "OK clusterDebug=" + std::to_string(renderer.GetClusterDebugMode());
            });

        registry.Register("render.procmesh", "<0|1> - draw a 256 m terrain around the origin whose vertices and meshlets are generated by an amplification + mesh shader, with no CPU-side mesh (DX12 mesh-shader GPUs, GBuffer only, casts no shadow; render.clusterdebug 1/2 colours meshlets / LOD levels); no argument: report current",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    const auto value = ParseInt(args[0]);
                    if (!value || (*value != 0 && *value != 1)) {
                        return "ERR usage: render.procmesh <0|1>";
                    }
                    renderer.SetProceduralMeshletEnabled(*value != 0);
                }
                return std::string("OK procMesh=") + (renderer.GetProceduralMeshletEnabled() ? "1" : "0");
            });

        registry.Register("render.shadowlodthreshold", "[texels] [c0..c3=texels|off] - target error of the cluster LOD test in the shadow cascades, in shadow-map texels; cN= overrides one cascade, off follows the shared value (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const auto report = [&renderer]() {
                    std::string out = "OK shadowLodThresholdPx=" + FormatFloat(renderer.GetClusterShadowLodThresholdPx());
                    for (uint32_t c = 0; c < 4u; ++c) {
                        const float overridePx = renderer.GetClusterShadowCascadeLodOverridePx(c);
                        out += " c" + std::to_string(c) + "=" + (overridePx >= 0.0f ? FormatFloat(overridePx) : std::string("off"));
                    }
                    return out;
                };
                const char* usage = "ERR usage: render.shadowlodthreshold [texels >= 0] [c0..c3=texels|off]";
                std::vector<std::string> keyArgs;
                for (size_t i = 0; i < args.size(); ++i) {
                    if (i == 0 && args[i].find('=') == std::string::npos) {
                        const auto value = ParseFloat(args[i]);
                        if (!value || *value < 0.0f) {
                            return usage;
                        }
                        renderer.SetClusterShadowLodThresholdPx(*value);
                        continue;
                    }
                    keyArgs.push_back(args[i]);
                }
                std::map<std::string, std::string> kv;
                if (!ParseKeyValues(keyArgs, { "c0", "c1", "c2", "c3" }, kv)) {
                    return usage;
                }
                for (const auto& [key, text] : kv) {
                    const uint32_t cascade = static_cast<uint32_t>(key[1] - '0');
                    if (text == "off") {
                        renderer.SetClusterShadowCascadeLodOverridePx(cascade, -1.0f);
                        continue;
                    }
                    const auto value = ParseFloat(text);
                    if (!value || *value < 0.0f) {
                        return usage;
                    }
                    renderer.SetClusterShadowCascadeLodOverridePx(cascade, *value);
                }
                return report();
            });

        registry.Register("render.clusterselectonly", "<0|1> - diagnostic: run the cluster-select CS for each cascade but skip the indirect draw, so render.gputime's Shadow figure splits into selection vs drawing (no argument: report current). Leaves the shadow map empty while on.",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return std::string("OK clusterShadowSelectOnly=") + (renderer.GetClusterShadowSelectOnly() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.clusterselectonly <0|1>";
                }
                renderer.SetClusterShadowSelectOnly(*value != 0);
                return std::string("OK clusterShadowSelectOnly=") + (renderer.GetClusterShadowSelectOnly() ? "1" : "0");
            });

        registry.Register("render.clusterselectstats", "<0|1> - diagnostic: make the cluster-select CS tally BVH nodes visited, traversal levels and cluster descs examined, reported by render.streamstats as nodes=/levels=/examined= (no argument: report current). Off by default so the steady-state path runs no extra atomics (their measured cost was below run-to-run noise).",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return std::string("OK clusterSelectStats=") + (renderer.GetClusterSelectStats() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.clusterselectstats <0|1>";
                }
                renderer.SetClusterSelectStats(*value != 0);
                return std::string("OK clusterSelectStats=") + (renderer.GetClusterSelectStats() ? "1" : "0");
            });

        registry.Register("render.lodthreshold", "<px> - target screen-space error of the cluster LOD test in pixels (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK lodThresholdPx=" + FormatFloat(renderer.GetClusterLodThresholdPx());
                }
                const auto value = ParseFloat(args[0]);
                if (!value || *value < 0.0f) {
                    return "ERR usage: render.lodthreshold <px >= 0>";
                }
                renderer.SetClusterLodThresholdPx(*value);
                return "OK lodThresholdPx=" + FormatFloat(renderer.GetClusterLodThresholdPx());
            });

        registry.Register("render.particles", "<0|1> - GPU particle rendering (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return std::string("OK particles=") + (app.GetParticlesEnabled() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.particles <0|1>";
                }
                app.SetParticlesEnabled(*value != 0);
                return std::string("OK particles=") + (app.GetParticlesEnabled() ? "1" : "0");
            });

        registry.Register("smoke", "<0|1> - volumetric smoke simulation and raymarch (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return std::string("OK smoke=") + (renderer.GetSmokeEnabled() ? "1" : "0") +
                           " jacobi=" + std::to_string(renderer.GetSmokeJacobiIterations());
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: smoke <0|1>";
                }
                renderer.SetSmokeEnabled(*value != 0);
                return std::string("OK smoke=") + (renderer.GetSmokeEnabled() ? "1" : "0");
            });

        registry.Register("smoke.wind", "<x> <y> <z> <strength> - ambient wind pushing the smoke (strength 0 disables)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK windStrength=" + std::to_string(renderer.GetSmokeWindStrength());
                }
                if (args.size() < 4u) {
                    return "ERR usage: smoke.wind <x> <y> <z> <strength>";
                }
                const auto x = ParseFloat(args[0]);
                const auto y = ParseFloat(args[1]);
                const auto z = ParseFloat(args[2]);
                const auto strength = ParseFloat(args[3]);
                if (!x || !y || !z || !strength || *strength < 0.0f) {
                    return "ERR usage: smoke.wind <x> <y> <z> <strength >= 0>";
                }
                renderer.SetSmokeWind(*x, *y, *z, *strength);
                return "OK windStrength=" + std::to_string(renderer.GetSmokeWindStrength());
            });

        registry.Register("smoke.vorticity", "<strength> - vorticity confinement (0 disables; advection dissipates swirl without it)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK vorticity=" + std::to_string(renderer.GetSmokeVorticity());
                }
                const auto strength = ParseFloat(args[0]);
                if (!strength || *strength < 0.0f) {
                    return "ERR usage: smoke.vorticity <strength >= 0>";
                }
                renderer.SetSmokeVorticity(*strength);
                return "OK vorticity=" + std::to_string(renderer.GetSmokeVorticity());
            });

        registry.Register("smoke.buoyancymode", "<0|1> - buoyancy driver: 0 density (legacy), 1 temperature (Fedkiw 2001 Boussinesq)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK buoyancyMode=" + std::to_string(static_cast<uint32_t>(renderer.GetSmokeBuoyancyMode()));
                }
                const auto mode = ParseInt(args[0]);
                if (!mode || (*mode != 0 && *mode != 1)) {
                    return "ERR usage: smoke.buoyancymode <0|1>";
                }
                renderer.SetSmokeBuoyancyMode(static_cast<SmokeVolumeSim::BuoyancyMode>(*mode));
                return "OK buoyancyMode=" + std::to_string(static_cast<uint32_t>(renderer.GetSmokeBuoyancyMode()));
            });

        registry.Register("smoke.temperature", "<beta> <alpha> <emitterTemperature> <coolingRate> - temperature-mode buoyancy coefficients",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const auto report = [&renderer]() {
                    const SmokeVolumeSim& sim = renderer.GetSmokeSim();
                    return "OK beta=" + std::to_string(sim.GetTemperatureBuoyancy()) +
                        " alpha=" + std::to_string(sim.GetDensityWeight()) +
                        " emitterT=" + std::to_string(sim.GetEmitterTemperature()) +
                        " cooling=" + std::to_string(sim.GetCoolingRate());
                };
                if (args.empty()) {
                    return report();
                }
                if (args.size() < 4u) {
                    return "ERR usage: smoke.temperature <beta> <alpha> <emitterT> <cooling> (all >= 0)";
                }
                const auto beta = ParseFloat(args[0]);
                const auto alpha = ParseFloat(args[1]);
                const auto emitterT = ParseFloat(args[2]);
                const auto cooling = ParseFloat(args[3]);
                if (!beta || !alpha || !emitterT || !cooling ||
                    *beta < 0.0f || *alpha < 0.0f || *emitterT < 0.0f || *cooling < 0.0f) {
                    return "ERR usage: smoke.temperature <beta> <alpha> <emitterT> <cooling> (all >= 0)";
                }
                renderer.SetSmokeTemperatureParams(*beta, *alpha, *emitterT, *cooling);
                return report();
            });

        registry.Register("smoke.emitter", "<x> <y> <z> [radius] - move the smoke source (world space)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() < 3u) {
                    return "ERR usage: smoke.emitter <x> <y> <z> [radius]";
                }
                const auto x = ParseFloat(args[0]);
                const auto y = ParseFloat(args[1]);
                const auto z = ParseFloat(args[2]);
                if (!x || !y || !z) {
                    return "ERR usage: smoke.emitter <x> <y> <z> [radius]";
                }
                float radius = 0.25f;
                if (args.size() >= 4u) {
                    const auto parsed = ParseFloat(args[3]);
                    if (!parsed || *parsed <= 0.0f) {
                        return "ERR usage: smoke.emitter <x> <y> <z> [radius > 0]";
                    }
                    radius = *parsed;
                }
                Internal::RendererAccess::Get(app).SetSmokeEmitter(*x, *y, *z, radius);
                return "OK emitter x=" + std::to_string(*x) + " y=" + std::to_string(*y) +
                       " z=" + std::to_string(*z) + " radius=" + std::to_string(radius);
            });

        registry.Register("smoke.volume", "<originX> <originY> <originZ> <cellSize> - place and scale the simulation box",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() < 4u) {
                    return "ERR usage: smoke.volume <originX> <originY> <originZ> <cellSize>";
                }
                const auto x = ParseFiniteFloat(args[0]);
                const auto y = ParseFiniteFloat(args[1]);
                const auto z = ParseFiniteFloat(args[2]);
                const auto cell = ParsePositiveFloat(args[3]);
                if (!x || !y || !z || !cell) {
                    return "ERR usage: smoke.volume <originX> <originY> <originZ> <cellSize > 0> (finite)";
                }
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                renderer.SetSmokeVolumeOrigin(*x, *y, *z);
                renderer.SetSmokeCellSize(*cell);
                return "OK volume origin=(" + std::to_string(*x) + "," + std::to_string(*y) + "," +
                       std::to_string(*z) + ") cellSize=" + std::to_string(*cell);
            });

        registry.Register("fluid.refraction", "<strength> - screen-space refraction offset of the water surface (0 disables the distortion)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK refraction=" + std::to_string(renderer.GetFluidRefractionStrength());
                }
                const auto strength = ParseFloat(args[0]);
                if (!strength || *strength < 0.0f) {
                    return "ERR usage: fluid.refraction <strength >= 0>";
                }
                renderer.SetFluidRefractionStrength(*strength);
                return "OK refraction=" + std::to_string(renderer.GetFluidRefractionStrength());
            });

        registry.Register("fluid.splash", "<x> <z> [radius] [strength] - inject a splash into the heightfield sim",
            [&app](const std::vector<std::string>& args) -> std::string {
                // The sample's own splash control is an ImGui button, which cannot be driven from
                // this pipe -- and a calm surface grows no foam, so verifying the foam shading
                // needs a way to disturb the water from outside the window.
                if (args.size() < 2u) {
                    return "ERR usage: fluid.splash <x> <z> [radius] [strength]";
                }
                const auto x = ParseFloat(args[0]);
                const auto z = ParseFloat(args[1]);
                if (!x || !z) {
                    return "ERR usage: fluid.splash <x> <z> [radius] [strength]";
                }
                float radius = 0.5f;
                float strength = 1.0f;
                if (args.size() >= 3u) {
                    const auto parsed = ParseFloat(args[2]);
                    if (!parsed || *parsed <= 0.0f) {
                        return "ERR usage: fluid.splash <x> <z> [radius > 0] [strength]";
                    }
                    radius = *parsed;
                }
                if (args.size() >= 4u) {
                    const auto parsed = ParseFloat(args[3]);
                    if (!parsed) {
                        return "ERR usage: fluid.splash <x> <z> [radius] [strength]";
                    }
                    strength = *parsed;
                }
                app.InjectFluidSplash(*x, *z, radius, strength);
                return "OK splash x=" + std::to_string(*x) + " z=" + std::to_string(*z) +
                       " radius=" + std::to_string(radius) + " strength=" + std::to_string(strength);
            });

        registry.Register("render.lensflare.mode", "<0|1|2> - lens flare method: 0 authored sprite table, 1 Silicon Studio procedural (CEDEC 2019), 2 ray traced (Capcom RE:2023)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK lensFlareMode=" + std::to_string(renderer.GetLensFlareMode());
                }
                const auto value = ParseInt(args[0]);
                if (!value || *value < 0 || *value > 2) {
                    return "ERR usage: render.lensflare.mode <0|1|2>";
                }
                renderer.SetLensFlareMode(*value);
                return "OK lensFlareMode=" + std::to_string(renderer.GetLensFlareMode());
            });

        registry.Register("render.lensflare.random", "[off|suggested] [rotate= deform= ringdir= ringedge= chroma=] - LF-1 per-ghost randomness of the Silicon Studio mode (0..1 each, chroma 0..0.3; no argument: report)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                LensFlareRandomness randomness = renderer.GetLensFlareRandomness();
                for (const std::string& arg : args) {
                    if (arg == "off") {
                        randomness = LensFlareRandomness{};
                        continue;
                    }
                    if (arg == "suggested") {
                        randomness = LensFlareRandomness{ 1.0f, 0.5f, 0.6f, 0.6f, 0.08f };
                        continue;
                    }
                    const size_t eq = arg.find('=');
                    const auto value = eq == std::string::npos ? std::nullopt : ParseFloat(arg.substr(eq + 1));
                    if (!value || *value < 0.0f) {
                        return "ERR bad argument: " + arg;
                    }
                    const std::string key = arg.substr(0, eq);
                    if (key == "rotate") randomness.rotate = *value;
                    else if (key == "deform") randomness.deform = *value;
                    else if (key == "ringdir") randomness.ringDirection = *value;
                    else if (key == "ringedge") randomness.ringEdge = *value;
                    else if (key == "chroma") randomness.chromatic = *value;
                    else return "ERR unknown key: " + key;
                }
                renderer.SetLensFlareRandomness(randomness);
                return "OK rotate=" + FormatFloat(randomness.rotate) + " deform=" + FormatFloat(randomness.deform) +
                       " ringdir=" + FormatFloat(randomness.ringDirection) + " ringedge=" + FormatFloat(randomness.ringEdge) +
                       " chroma=" + FormatFloat(randomness.chromatic);
            });

        registry.Register("render.lensflare", "<0|1> [intensity] [blades] - ghost lens flare (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const auto report = [&renderer]() {
                    return std::string("OK lensFlare=") + (renderer.GetLensFlareEnabled() ? "1" : "0") +
                           " intensity=" + std::to_string(renderer.GetLensFlareIntensity()) +
                           " blades=" + std::to_string(renderer.GetLensFlareBladeCount());
                };
                if (args.empty()) {
                    return report();
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.lensflare <0|1> [intensity] [blades]";
                }
                renderer.SetLensFlareEnabled(*value != 0);
                if (args.size() >= 2u) {
                    const auto intensity = ParseFloat(args[1]);
                    if (!intensity || *intensity < 0.0f) {
                        return "ERR usage: render.lensflare <0|1> [intensity >= 0] [blades]";
                    }
                    renderer.SetLensFlareIntensity(*intensity);
                }
                if (args.size() >= 3u) {
                    const auto blades = ParseInt(args[2]);
                    if (!blades || *blades < 3) {
                        return "ERR usage: render.lensflare <0|1> [intensity] [blades >= 3]";
                    }
                    renderer.SetLensFlareBladeCount(*blades);
                }
                return report();
            });

        registry.Register("render.depthsplit", "<0|1> [position 0..1] [range m] | view <name> - final image left, scene depth or a GBuffer input right of a divider (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty() && args[0] == "view") {
                    // Picks what the right side shows; does not turn the split on by itself.
                    int found = -1;
                    for (int i = 0; i < static_cast<int>(SplitViewMode::Count); ++i) {
                        if (args.size() == 2u && args[1] == SPLIT_VIEW_NAMES[i]) {
                            found = i;
                        }
                    }
                    if (found < 0) {
                        std::string usage = "ERR usage: render.depthsplit view <";
                        for (int i = 0; i < static_cast<int>(SplitViewMode::Count); ++i) {
                            usage += (i == 0 ? "" : "|");
                            usage += SPLIT_VIEW_NAMES[i];
                        }
                        return usage + ">";
                    }
                    renderer.SetDepthSplitView(static_cast<SplitViewMode>(found));
                } else if (!args.empty()) {
                    constexpr const char* USAGE = "ERR usage: render.depthsplit <0|1> [position 0..1] [range m > 0] | view <name>";
                    const auto value = ParseInt(args[0]);
                    if (!value || (*value != 0 && *value != 1)) {
                        return USAGE;
                    }
                    std::optional<float> position;
                    std::optional<float> range;
                    if (args.size() >= 2u) {
                        position = ParseFiniteFloat(args[1]);
                        if (!position || *position < 0.0f || *position > 1.0f) {
                            return USAGE;
                        }
                    }
                    if (args.size() >= 3u) {
                        range = ParsePositiveFloat(args[2]);
                        if (!range) {
                            return USAGE;
                        }
                    }
                    renderer.SetDepthSplitEnabled(*value != 0);
                    if (position) {
                        renderer.SetDepthSplitPosition(*position);
                    }
                    if (range) {
                        renderer.SetDepthSplitRange(*range);
                    }
                }
                return std::string("OK depthSplit=") + (renderer.GetDepthSplitEnabled() ? "1" : "0") +
                       " position=" + FormatFloat(renderer.GetDepthSplitPosition()) +
                       " range=" + FormatFloat(renderer.GetDepthSplitRange()) +
                       " view=" + SPLIT_VIEW_NAMES[static_cast<int>(renderer.GetDepthSplitView())];
            });

        registry.Register("render.lightshaft", "<0|1> [intensity] - god rays (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const auto report = [&renderer]() {
                    return std::string("OK lightShaft=") + (renderer.GetLightShaftEnabled() ? "1" : "0") +
                           " intensity=" + std::to_string(renderer.GetLightShaftIntensity());
                };
                if (args.empty()) {
                    return report();
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.lightshaft <0|1> [intensity]";
                }
                renderer.SetLightShaftEnabled(*value != 0);
                if (args.size() >= 2u) {
                    const auto intensity = ParseFloat(args[1]);
                    if (!intensity || *intensity < 0.0f) {
                        return "ERR usage: render.lightshaft <0|1> [intensity >= 0]";
                    }
                    renderer.SetLightShaftIntensity(*intensity);
                }
                return report();
            });

        registry.Register("render.watercolor",
            "[0|1] [density= edge= edgewidth= gran= bleed= bleedradius= bleeddepth= paper= shade= paperrgb=r,g,b "
            "wobble= wobblescale= dry= kuwahara= kuwaharaq=] - W1-W3 watercolor post-process (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                WatercolorSettings s = renderer.GetWatercolorSettings();
                const char* const kUsage =
                    "ERR usage: render.watercolor [0|1] [density= edge= edgewidth= gran= bleed= bleedradius= "
                    "bleeddepth= paper= shade= paperrgb=r,g,b wobble= wobblescale= dry= kuwahara= kuwaharaq=]";
                std::vector<std::string> keyArgs = args;
                if (!keyArgs.empty() && keyArgs[0].find('=') == std::string::npos) {
                    const auto value = ParseInt(keyArgs[0]);
                    if (!value || (*value != 0 && *value != 1)) {
                        return kUsage;
                    }
                    s.enabled = (*value != 0);
                    keyArgs.erase(keyArgs.begin());
                }
                std::map<std::string, std::string> kv;
                if (!ParseKeyValues(keyArgs, { "density", "edge", "edgewidth", "gran", "bleed", "bleedradius",
                                               "bleeddepth", "paper", "shade", "paperrgb", "wobble", "wobblescale",
                                               "dry", "kuwahara", "kuwaharaq" }, kv)) {
                    return kUsage;
                }
                const std::pair<const char*, float*> floats[] = {
                    { "density", &s.density }, { "edge", &s.edgeDarkening }, { "edgewidth", &s.edgeWidthPx },
                    { "gran", &s.granulation }, { "bleed", &s.bleed }, { "bleedradius", &s.bleedRadiusPx },
                    { "bleeddepth", &s.bleedDepth }, { "paper", &s.paperScalePx }, { "shade", &s.paperShade },
                    { "wobble", &s.wobblePx }, { "wobblescale", &s.wobbleScalePx }, { "dry", &s.dryBrush },
                    { "kuwahara", &s.kuwaharaRadiusPx }, { "kuwaharaq", &s.kuwaharaSharpness },
                };
                for (const auto& [key, target] : floats) {
                    const auto it = kv.find(key);
                    if (it == kv.end()) {
                        continue;
                    }
                    const auto value = ParseFloat(it->second);
                    if (!value || *value < 0.0f) {
                        return std::string("ERR ") + key + " must be a number >= 0";
                    }
                    *target = *value;
                }
                if (const auto it = kv.find("paperrgb"); it != kv.end() && !ParseFloat3(it->second, s.paperColor)) {
                    return "ERR paperrgb=r,g,b";
                }
                s.bleed = std::min(s.bleed, 1.0f);
                s.bleedRadiusPx = std::min(s.bleedRadiusPx, 64.0f);
                s.wobblePx = std::min(s.wobblePx, 16.0f);
                s.wobbleScalePx = std::max(s.wobbleScalePx, 1.0f);
                s.dryBrush = std::min(s.dryBrush, 1.0f);
                s.kuwaharaRadiusPx = s.kuwaharaRadiusPx > 0.0f ? std::clamp(s.kuwaharaRadiusPx, 2.0f, 12.0f) : 0.0f;
                // ParseFloat accepts "nan", which passes the >= 0 test and std::clamp.
                s.kuwaharaSharpness = std::isfinite(s.kuwaharaSharpness) ? std::clamp(s.kuwaharaSharpness, 1.0f, 16.0f) : 8.0f;
                renderer.SetWatercolorSettings(s);
                return std::string("OK watercolor=") + (s.enabled ? "1" : "0") +
                       " density=" + FormatFloat(s.density) + " edge=" + FormatFloat(s.edgeDarkening) +
                       " edgewidth=" + FormatFloat(s.edgeWidthPx) + " gran=" + FormatFloat(s.granulation) +
                       " bleed=" + FormatFloat(s.bleed) + " bleedradius=" + FormatFloat(s.bleedRadiusPx) +
                       " bleeddepth=" + FormatFloat(s.bleedDepth) + " paper=" + FormatFloat(s.paperScalePx) +
                       " shade=" + FormatFloat(s.paperShade) + " paperrgb=" + FormatFloat(s.paperColor[0]) + "," +
                       FormatFloat(s.paperColor[1]) + "," + FormatFloat(s.paperColor[2]) +
                       " wobble=" + FormatFloat(s.wobblePx) + " wobblescale=" + FormatFloat(s.wobbleScalePx) +
                       " dry=" + FormatFloat(s.dryBrush) + " kuwahara=" + FormatFloat(s.kuwaharaRadiusPx) +
                       " kuwaharaq=" + FormatFloat(s.kuwaharaSharpness);
            });

        registry.Register("render.bloom", "<0|1> [intensity] [radius] - mip-chain bloom before tone mapping (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const auto report = [&renderer]() {
                    return std::string("OK bloom=") + (renderer.GetBloomEnabled() ? "1" : "0") +
                           " intensity=" + std::to_string(renderer.GetBloomIntensity()) +
                           " radius=" + std::to_string(renderer.GetBloomRadius());
                };
                if (args.empty()) {
                    return report();
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.bloom <0|1> [intensity] [radius]";
                }
                if (args.size() >= 2u) {
                    const auto intensity = ParseFloat(args[1]);
                    if (!intensity || *intensity < 0.0f || *intensity > 1.0f) {
                        return "ERR usage: render.bloom <0|1> [intensity 0..1] [radius]";
                    }
                    renderer.SetBloomIntensity(*intensity);
                }
                if (args.size() >= 3u) {
                    const auto radius = ParseFloat(args[2]);
                    if (!radius || *radius <= 0.0f) {
                        return "ERR usage: render.bloom <0|1> [intensity] [radius > 0]";
                    }
                    renderer.SetBloomRadius(*radius);
                }
                renderer.SetBloomEnabled(*value != 0);
                return report();
            });

        registry.Register("render.upscale", "[scale 0.25..1] [jitter 0|1] [mv 0|1] | selftest - temporal upscaling inputs "
                          "(render size, Halton jitter, motion vectors, mip bias); changes apply next frame",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty() && args[0] == "selftest") {
                    return renderer.RunTemporalUpscaleSelfTest();
                }
                // Validate every argument before applying any, so a rejected command changes nothing.
                const auto scale = args.size() >= 1u ? ParsePositiveFloat(args[0]) : std::optional<float>();
                const auto jitter = args.size() >= 2u ? ParseInt(args[1]) : std::optional<int>();
                const auto mv = args.size() >= 3u ? ParseInt(args[2]) : std::optional<int>();
                if (args.size() > 3u || (args.size() >= 1u && (!scale || *scale < 0.25f || *scale > 1.0f)) ||
                    (args.size() >= 2u && (!jitter || (*jitter != 0 && *jitter != 1))) ||
                    (args.size() >= 3u && (!mv || (*mv != 0 && *mv != 1)))) {
                    return "ERR usage: render.upscale [scale 0.25..1] [jitter 0|1] [mv 0|1] | selftest";
                }
                if (scale) {
                    renderer.SetRenderScale(*scale);
                }
                if (jitter) {
                    renderer.SetTemporalJitterEnabled(*jitter != 0);
                }
                if (mv) {
                    renderer.SetMotionVectorsEnabled(*mv != 0);
                }
                // Settings as set; the rest is what the last recorded frame used.
                const RenderEngine::TemporalUpscaleState s = renderer.GetTemporalUpscaleState();
                return "OK scale=" + FormatFloat(renderer.GetRenderScale()) +
                       " jitter=" + (renderer.GetTemporalJitterEnabled() ? "1" : "0") +
                       " mv=" + (renderer.GetMotionVectorsEnabled() ? "1" : "0") +
                       " render=" + std::to_string(s.renderWidth) + "x" + std::to_string(s.renderHeight) +
                       " output=" + std::to_string(s.outputWidth) + "x" + std::to_string(s.outputHeight) +
                       " jitterPx=" + FormatFloat(s.jitterPixels[0]) + "," + FormatFloat(s.jitterPixels[1]) +
                       " phases=" + std::to_string(s.jitterPhaseCount) + " mipBias=" + FormatFloat(s.mipBias) +
                       " mvActive=" + (s.motionVectorsActive ? "1" : "0");
            });

        registry.Register("render.upscaler", "[none|fsr|taa] - temporal upscaler run before the tone map (fsr: AMD SDK, "
                          "taa: own temporal AA for scale 1; both need render.upscale jitter 1 and mv 1); no argument: "
                          "report. Changes apply next frame",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.size() > 1u) {
                    return "ERR usage: render.upscaler [none|fsr|taa]";
                }
                if (args.size() == 1u) {
                    if (args[0] == "none") {
                        renderer.SetTemporalUpscaler(TemporalUpscalerKind::None);
                    } else if (args[0] == "fsr") {
                        renderer.SetTemporalUpscaler(TemporalUpscalerKind::Fsr);
                    } else if (args[0] == "taa") {
                        renderer.SetTemporalUpscaler(TemporalUpscalerKind::Taa);
                    } else {
                        return "ERR usage: render.upscaler [none|fsr|taa]";
                    }
                }
                // active and status are what the last recorded frame did; the status text goes last
                // because it may contain spaces.
                const TemporalUpscalerKind kind = renderer.GetTemporalUpscaler();
                const char* name = kind == TemporalUpscalerKind::Fsr ? "fsr"
                                 : kind == TemporalUpscalerKind::Taa ? "taa" : "none";
                return std::string("OK upscaler=") + name +
                       " active=" + (renderer.GetTemporalUpscaleState().upscalerActive ? "1" : "0") +
                       " status=" + renderer.GetTemporalUpscalerStatus();
            });

        registry.Register("render.nativeshadow", "<0|1> - directional shadow map on the native (non-DX12) mesh path (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return std::string("OK nativeShadow=") + (renderer.GetNativeShadowEnabled() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.nativeshadow <0|1>";
                }
                renderer.SetNativeShadowEnabled(*value != 0);
                return std::string("OK nativeShadow=") + (renderer.GetNativeShadowEnabled() ? "1" : "0");
            });

        registry.Register("render.clustergpucull", "<0|1> - GPU BVH traversal + ExecuteIndirect for the directional-shadow cluster path (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return std::string("OK clusterGpuCull=") + (renderer.GetClusterGpuCulling() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.clustergpucull <0|1>";
                }
                renderer.SetClusterGpuCulling(*value != 0);
                return std::string("OK clusterGpuCull=") + (renderer.GetClusterGpuCulling() ? "1" : "0");
            });

        registry.Register("render.clustergpumain", "<0|1> - GPU-driven (ExecuteIndirect) main-view GBuffer cluster draw; needs render.clustergpucull 1, else the CPU-driven draw (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return std::string("OK clusterGpuMain=") + (renderer.GetClusterGpuMainView() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.clustergpumain <0|1>";
                }
                renderer.SetClusterGpuMainView(*value != 0);
                return std::string("OK clusterGpuMain=") + (renderer.GetClusterGpuMainView() ? "1" : "0");
            });

        registry.Register("render.vgraster", "<ms|cpu|compute|workgraph|0|1|2|3> - how the virtual-geometry GBuffer draw selects and rasterizes clusters: mesh shader (AS/MS), CPU multithreaded cull + VS, compute cull + VS ExecuteIndirect, or the same cull as a D3D12 work graph (DX12 only, compute when workGraphValid=0); cpu/compute/workgraph skip GPU main view, VG-a occlusion and cluster shadows (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                static const char* const kNames[4] = { "ms", "cpu", "compute", "workgraph" };
                const auto report = [&renderer]() {
                    return std::string("OK vgRaster=") + kNames[renderer.GetClusterRasterMode() % 4u] +
                           " vertexRasterValid=" + (renderer.IsClusterVertexRasterValid() ? "1" : "0") +
                           " workGraphValid=" + (renderer.IsClusterVertexRasterWorkGraphValid() ? "1" : "0");
                };
                if (args.empty()) {
                    return report();
                }
                int mode = -1;
                for (int i = 0; i < 4; ++i) {
                    if (args[0] == kNames[i] || args[0] == std::to_string(i)) {
                        mode = i;
                    }
                }
                if (mode < 0) {
                    return "ERR usage: render.vgraster <ms|cpu|compute|workgraph|0|1|2|3>";
                }
                renderer.SetClusterRasterMode(static_cast<uint32_t>(mode));
                return report();
            });

        registry.Register("render.vgocclusion", "[0|1|status] | shadow 0|1 | shadowhzb <size> - VG-a two-pass HZB occlusion of the GPU-driven main-view cluster draw (render.meshshader 1, render.clustergpumain 1), or of each GPU-culled directional shadow cascade (shadow); status prints the counts of the last completed frame (main view, then c0..c3)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                auto counts = [](const RenderEngine::ClusterOcclusionStats& stats) {
                    return std::string(" valid=") + (stats.valid ? "1" : "0") +
                           " pass1Visible=" + std::to_string(stats.passOneVisible) +
                           " candidates=" + std::to_string(stats.candidates) +
                           " drawnWhenFull=" + std::to_string(stats.drawnWhenFull) +
                           " recovered=" + std::to_string(stats.recovered) +
                           " culled=" + std::to_string(stats.candidates >= stats.recovered ? stats.candidates - stats.recovered : 0u);
                };
                auto status = [&renderer, &counts]() {
                    std::string out = std::string("OK vgOcclusion=") + (renderer.GetClusterOcclusion() ? "1" : "0") +
                                      counts(renderer.GetClusterOcclusionStats()) +
                                      " | shadow=" + (renderer.GetClusterShadowOcclusion() ? "1" : "0") +
                                      " shadowHzb=" + std::to_string(renderer.GetClusterShadowHzbMaxSize());
                    for (uint32_t c = 0; c < 4u; ++c) {
                        const RenderEngine::ClusterOcclusionStats& stats = renderer.GetClusterShadowOcclusionStats(c);
                        out += " c" + std::to_string(c) + ":" + std::to_string(stats.valid ? 1 : 0) + "/" +
                               std::to_string(stats.passOneVisible) + "/" + std::to_string(stats.candidates) + "/" +
                               std::to_string(stats.recovered);
                    }
                    return out + " (valid/pass1Visible/candidates/recovered)";
                };
                if (args.empty() || args[0] == "status") {
                    return status();
                }
                if (args[0] == "shadow") {
                    const auto value = args.size() >= 2 ? ParseInt(args[1]) : std::nullopt;
                    if (!value || (*value != 0 && *value != 1)) {
                        return "ERR usage: render.vgocclusion shadow 0|1";
                    }
                    renderer.SetClusterShadowOcclusion(*value != 0);
                    return status();
                }
                if (args[0] == "shadowhzb") {
                    const auto value = args.size() >= 2 ? ParseInt(args[1]) : std::nullopt;
                    if (!value || *value < 16 || *value > 4096) {
                        return "ERR usage: render.vgocclusion shadowhzb <16..4096>";
                    }
                    renderer.SetClusterShadowHzbMaxSize(static_cast<uint32_t>(*value));
                    return status();
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.vgocclusion [0|1|status] | shadow 0|1";
                }
                renderer.SetClusterOcclusion(*value != 0);
                return status();
            });

        registry.Register("render.clusterstats", "last frame's virtual-geometry draw: items considered/drawn and amplification groups dispatched",
            [&app](const std::vector<std::string>&) -> std::string {
                const ClusterDrawStats& stats = Internal::RendererAccess::Get(app).GetLastClusterDrawStats();
                const ClusterDrawStats& shadowStats = Internal::RendererAccess::Get(app).GetLastClusterShadowStats();
                return "OK itemsConsidered=" + std::to_string(stats.itemsConsidered) +
                       " itemsDrawn=" + std::to_string(stats.itemsDrawn) +
                       " clustersDispatched=" + std::to_string(stats.clustersDispatched) +
                       " shadowItemsDrawn=" + std::to_string(shadowStats.itemsDrawn) +
                       " shadowClustersDispatched=" + std::to_string(shadowStats.clustersDispatched) +
                       " gpuCulling=" + (Internal::RendererAccess::Get(app).GetClusterGpuCulling() ? "1" : "0") +
                       " gpuVisibleTotal=" + std::to_string(Internal::RendererAccess::Get(app).GetClusterStreamingFeedback().GetStats().visibleClustersTotal);
            });

        registry.Register("render.streamstats", "GPU cluster-selection feedback of the last completed frame: visible clusters per view and the wanted-group set that geometry streaming will request",
            [&app](const std::vector<std::string>&) -> std::string {
                return Internal::RendererAccess::Get(app).GetClusterStreamingFeedback().FormatReport() + " | " +
                       Internal::RendererAccess::Get(app).GetClusterResidency().FormatReport() + " | " +
                       Internal::RendererAccess::Get(app).GetClusterPagePool().FormatReport();
            });

        registry.Register("render.srvheap", "shader-visible SRV heap: slots allocated so far (never freed) and capacity",
            [&app](const std::vector<std::string>&) -> std::string {
                const SrvDescriptorAllocator& srv = Internal::RendererAccess::Get(app).GetSrvAllocator();
                char buffer[64] = {};
                std::snprintf(buffer, sizeof(buffer), "OK used=%u capacity=%u", srv.GetUsedCount(), srv.GetCapacity());
                return buffer;
            });

        registry.Register("render.pagestats", "virtual-geometry group pages (streaming unit): count, bytes, min/max/avg page size, section bytes",
            [&app](const std::vector<std::string>&) -> std::string {
                SceneSubmitter& submitter = Internal::RendererAccess::Get(app).GetSceneSubmitter();
                submitter.EnsureClusterDagGpuBuilt();
                const ClusterPageStore& pages = submitter.GetClusterPageStore();
                return pages.IsBuilt() ? pages.FormatReport() : std::string("ERR cluster pages not built (no meshes or no device)");
            });

        registry.Register("render.pagestore", "[ram|disk|verify|async 0|1] - where virtual-geometry page bodies live: RAM, or a memory-mapped page file next to the DAG cache; async 1 (default) reads a mapped page on a worker before its first copy (no argument: report, like render.pagestats)",
            [&app](const std::vector<std::string>& args) -> std::string {
                SceneSubmitter& submitter = Internal::RendererAccess::Get(app).GetSceneSubmitter();
                submitter.EnsureClusterDagGpuBuilt();
                if (!args.empty() && args[0] == "async") {
                    if (args.size() < 2 || (args[1] != "0" && args[1] != "1")) {
                        return "ERR usage: render.pagestore async 0|1";
                    }
                    submitter.SetClusterPagePrefetch(args[1] == "1");
                    const ClusterPageStore& pages = submitter.GetClusterPageStore();
                    return pages.IsBuilt() ? pages.FormatReport() : std::string("ERR cluster pages not built (no meshes or no device)");
                }
                if (!args.empty() && args[0] == "verify") {
                    uint64_t hash = 0;
                    const bool ok = submitter.GetClusterPageStore().VerifyContent(hash);
                    char buffer[64] = {};
                    std::snprintf(buffer, sizeof(buffer), " hash=%016llx", static_cast<unsigned long long>(hash));
                    return std::string(ok ? "OK" : "ERR mismatch") + buffer;
                }
                if (!args.empty()) {
                    if (args[0] != "ram" && args[0] != "disk") {
                        return "ERR usage: render.pagestore [ram|disk|verify|async 0|1]";
                    }
                    const bool ok = submitter.SetClusterPageBacking(
                        args[0] == "disk" ? ClusterPageBacking::Disk : ClusterPageBacking::Ram);
                    if (!ok) {
                        return "ERR " + submitter.GetClusterPageStore().FormatReport();
                    }
                }
                const ClusterPageStore& pages = submitter.GetClusterPageStore();
                return pages.IsBuilt() ? pages.FormatReport() : std::string("ERR cluster pages not built (no meshes or no device)");
            });

        registry.Register("render.poolstats","GPU page pool residency: resident bytes, ring upload usage, page copies this frame, free-list fragmentation and why loads were deferred (ring/poolFull/pendingFree/fragmentation)",
            [&app](const std::vector<std::string>& args) -> std::string {
                // "render.poolstats reset" clears the peak-load record first, so a swap can be timed
                // without the boot fill -- the largest and noisiest swap of the run -- masking it.
                if (!args.empty() && args[0] == "reset") {
                    Internal::RendererAccess::Get(app).GetClusterPagePool().ResetPeakLoadStats();
                }
                return Internal::RendererAccess::Get(app).GetClusterPagePool().FormatReport();
            });

        registry.Register("render.streamretention", "<frames> - keep a virtual-geometry group resident for this many frames after it was last requested (0 = evict purely by age; no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK streamRetentionFrames=" + std::to_string(renderer.GetClusterStreamRetentionFrames());
                }
                const auto value = ParseInt(args[0]);
                if (!value || *value < 0) {
                    return "ERR usage: render.streamretention <frames >= 0>";
                }
                renderer.SetClusterStreamRetentionFrames(static_cast<uint32_t>(*value));
                return "OK streamRetentionFrames=" + std::to_string(renderer.GetClusterStreamRetentionFrames());
            });

        registry.Register("render.streambudget", "<groups> - virtual-geometry residency budget in DAG groups (no argument: report current; 0 = unlimited)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK streamBudgetGroups=" + std::to_string(renderer.GetClusterStreamBudgetGroups());
                }
                const auto value = ParseInt(args[0]);
                if (!value || *value < 0) {
                    return "ERR usage: render.streambudget <groups >= 0>";
                }
                renderer.SetClusterStreamBudgetGroups(static_cast<uint32_t>(*value));
                return "OK streamBudgetGroups=" + std::to_string(renderer.GetClusterStreamBudgetGroups());
            });

        registry.Register("render.gbuffer", "<index|name> - set the GBuffer debug view; 'list' enumerates them",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "ERR usage: render.gbuffer <index|name|list>";
                }
                if (ToLower(args[0]) == "list") {
                    std::string out = "OK";
                    for (size_t i = 0; i < kGBufferViewCount; ++i) {
                        out += " " + std::to_string(i) + "=" + kGBufferViewNames[i];
                    }
                    return out;
                }

                int index = -1;
                bool resolved = false;
                if (const auto parsed = ParseInt(args[0])) {
                    index = *parsed;
                    resolved = true;
                } else {
                    index = FindGBufferViewByName(args[0]);
                    resolved = index >= 0;
                }
                if (!resolved) {
                    return "ERR unknown view (try render.gbuffer list)";
                }
                if (index < 0 || static_cast<size_t>(index) >= kGBufferViewCount) {
                    return "ERR index out of range 0.." + std::to_string(kGBufferViewCount - 1);
                }

                app.SetGBufferDebugViewIndex(index);
                // SetGBufferDebugView silently forces FinalLit when the render path is not
                // Raster, so the read-back may differ from the index just requested.
                return "OK gbufferView=" + GBufferViewLabel(app.GetGBufferDebugViewIndex());
            });

        registry.Register("render.exposure", "<f> | auto [on|off|status] [key= comp= min= max= speed=] - set tone-map exposure (no argument: report current); auto meters SceneColor on the GPU",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!args.empty() && args[0] == "auto") {
                    RenderEngine& renderer = Internal::RendererAccess::Get(app);
                    const auto report = [&renderer, &app]() {
                        const AutoExposure& ae = renderer.GetAutoExposure();
                        const AutoExposureSettings& s = renderer.GetAutoExposureSettings();
                        return std::string("OK auto=") + (renderer.GetAutoExposureEnabled() ? "1" : "0") +
                               " exposure=" + FormatFloat(renderer.GetEffectiveExposure()) +
                               " manual=" + FormatFloat(app.GetExposure()) +
                               " target=" + FormatFloat(ae.GetTargetExposure()) +
                               " avgLum=" + FormatFloat(ae.GetAverageLuminance()) +
                               " samples=" + FormatFloat(ae.GetSampleCount()) +
                               " reads=" + std::to_string(ae.GetReadCount()) +
                               " ready=" + (ae.IsReady() ? "1" : "0") +
                               " key=" + FormatFloat(s.key) + " comp=" + FormatFloat(s.compensationEv) +
                               " min=" + FormatFloat(s.minExposure) + " max=" + FormatFloat(s.maxExposure) +
                               " speed=" + FormatFloat(s.speed);
                    };
                    const std::string usage =
                        "ERR usage: render.exposure auto [on|off|status] [key= comp= min= max= speed=]";
                    std::vector<std::string> keyArgs;
                    std::optional<bool> enable;
                    for (size_t i = 1; i < args.size(); ++i) {
                        if (args[i] == "status") {
                            continue;
                        }
                        if (const auto onOff = ParseOnOff(args[i])) {
                            enable = *onOff;
                            continue;
                        }
                        keyArgs.push_back(args[i]);
                    }
                    std::map<std::string, std::string> kv;
                    if (!ParseKeyValues(keyArgs, { "key", "comp", "min", "max", "speed" }, kv)) {
                        return usage;
                    }
                    AutoExposureSettings s = renderer.GetAutoExposureSettings();
                    for (const auto& [key, text] : kv) {
                        const auto value = ParseFloat(text);
                        if (!value || !std::isfinite(*value)) {
                            return usage;
                        }
                        if (key == "key") {
                            if (*value <= 0.0f) { return "ERR key must be > 0"; }
                            s.key = *value;
                        } else if (key == "comp") {
                            s.compensationEv = *value;
                        } else if (key == "min") {
                            if (*value <= 0.0f) { return "ERR min must be > 0"; }
                            s.minExposure = *value;
                        } else if (key == "max") {
                            if (*value <= 0.0f) { return "ERR max must be > 0"; }
                            s.maxExposure = *value;
                        } else if (key == "speed") {
                            if (*value < 0.0f) { return "ERR speed must be >= 0"; }
                            s.speed = *value;
                        }
                    }
                    if (s.minExposure > s.maxExposure) {
                        return "ERR min must be <= max";
                    }
                    renderer.SetAutoExposureSettings(s);
                    if (enable) {
                        renderer.SetAutoExposureEnabled(*enable);
                    }
                    return report();
                }
                if (args.empty()) {
                    return "OK exposure=" + FormatFloat(app.GetExposure());
                }
                const auto value = ParseFloat(args[0]);
                if (!value) {
                    return "ERR argument must be a number";
                }
                app.SetExposure(*value);
                return "OK exposure=" + FormatFloat(app.GetExposure());
            });

        // Default off (RenderSettings::enableHdrOutput); the swap chain format / colour space only
        // change on the next ResizeViewport (resize the window to apply after toggling -- see the
        // comment on ResizeViewport in Renderer.cpp for why). Also silently stays SDR when the
        // attached display does not report DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 support.
        registry.Register("render.hdr", "<0|1> - enable HDR10 (PQ/Rec.2020) swap chain output, DX12 raster path only; takes effect on the next resize (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return std::string("OK hdr=") + (renderer.GetEnableHdrOutput() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.hdr <0|1>";
                }
                renderer.SetEnableHdrOutput(*value != 0);
                return std::string("OK hdr=") + (renderer.GetEnableHdrOutput() ? "1" : "0");
            });

        registry.Register("render.paperwhite", "<nits> - HDR10 paper-white luminance used by the PQ encode (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return "OK paperWhiteNits=" + FormatFloat(renderer.GetHdrPaperWhiteNits());
                }
                const auto value = ParseFloat(args[0]);
                if (!value || *value <= 0.0f) {
                    return "ERR usage: render.paperwhite <nits > 0>";
                }
                renderer.SetHdrPaperWhiteNits(*value);
                return "OK paperWhiteNits=" + FormatFloat(renderer.GetHdrPaperWhiteNits());
            });

        registry.Register("render.nearclip", "<f> - set camera near clip plane (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                Camera* camera = app.GetViewCamera();
                if (!camera) {
                    return "ERR no active camera";
                }
                if (args.empty()) {
                    return "OK nearClip=" + FormatFloat(camera->NearClip());
                }
                const auto value = ParseFloat(args[0]);
                if (!value || *value <= 0.0f) {
                    return "ERR argument must be a positive number";
                }
                camera->SetClipPlanes(*value, camera->FarClip());
                return "OK nearClip=" + FormatFloat(camera->NearClip());
            });

        registry.Register("render.farclip", "<f> - set camera far clip plane (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                Camera* camera = app.GetViewCamera();
                if (!camera) {
                    return "ERR no active camera";
                }
                if (args.empty()) {
                    return "OK farClip=" + FormatFloat(camera->FarClip());
                }
                const auto value = ParseFloat(args[0]);
                if (!value || *value <= 0.0f) {
                    return "ERR argument must be a positive number";
                }
                camera->SetClipPlanes(camera->NearClip(), *value);
                return "OK farClip=" + FormatFloat(camera->FarClip());
            });

        registry.Register("render.shadowdistance", "<f> - set directional shadow distance (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "OK shadowDistance=" + FormatFloat(Internal::RendererAccess::Get(app).GetShadowDistance());
                }
                const auto value = ParseFloat(args[0]);
                if (!value || *value <= 0.0f) {
                    return "ERR argument must be a positive number";
                }
                Internal::RendererAccess::Get(app).SetShadowDistance(*value);
                return "OK shadowDistance=" + FormatFloat(Internal::RendererAccess::Get(app).GetShadowDistance());
            });

        registry.Register("render.vsm", "selftest | layout [height] | gpu [w h] | raster [w h] | frame [0|1] | status - virtual shadow map (UE-style clipmap pages); gpu: GPU page marking + allocation vs the CPU reference on a synthetic view; raster: caster pass into the physical pool vs a CPU rasteriser (both block, DX12); frame: mark, allocate and draw the scene's static casters every frame (DX12); status: page and pool counts of the frame path (3 frames late)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty() || args[0] == "selftest") {
                    return Renderer::VirtualShadow::RunVirtualShadowSelfTest();
                }
                if (args[0] == "layout") {
                    float height = 720.0f;
                    if (args.size() > 1) {
                        const auto value = ParseFloat(args[1]);
                        if (!value || *value < 1.0f) {
                            return "ERR height must be >= 1";
                        }
                        height = *value;
                    }
                    const RenderCameraProxy& camera = app.GetViewCameraProxy();
                    const auto light = Internal::RendererAccess::Get(app).GetDirectionalLightSettings();
                    float lightForward[3] = {};
                    Common::Math::DirectionFromYawPitch(light.yaw, light.pitch, lightForward);
                    float tanHalfFovX = 0.0f;
                    float tanHalfFovY = 0.0f;
                    Common::Math::PerspectiveTanHalfFov(camera.projection, tanHalfFovX, tanHalfFovY);
                    const float pixelAngle = 2.0f * tanHalfFovY / height;
                    return Renderer::VirtualShadow::DescribeVirtualShadowLayout(lightForward, camera.cameraPosition, pixelAngle);
                }
                if (args[0] == "gpu" || args[0] == "raster") {
                    uint32_t width = 1280;
                    uint32_t height = 720;
                    if (args.size() == 3) {
                        const auto w = ParseInt(args[1]);
                        const auto h = ParseInt(args[2]);
                        if (!w || !h || *w < 1 || *h < 1 || *w > 8192 || *h > 8192) {
                            return "ERR width and height must be in 1..8192";
                        }
                        width = static_cast<uint32_t>(*w);
                        height = static_cast<uint32_t>(*h);
                    } else if (args.size() != 1) {
                        return "ERR usage: render.vsm " + args[0] + " [w h]";
                    }
                    return Internal::RendererAccess::Get(app).RunVirtualShadowCheck(args[0] == "raster", width, height);
                }
                if (args[0] == "frame") {
                    RenderEngine& renderer = Internal::RendererAccess::Get(app);
                    if (args.size() == 2) {
                        if (args[1] != "0" && args[1] != "1") {
                            return "ERR usage: render.vsm frame [0|1]";
                        }
                        std::string error;
                        if (!renderer.SetVirtualShadowFrameEnabled(args[1] == "1", error)) {
                            return "ERR " + error;
                        }
                    } else if (args.size() != 1) {
                        return "ERR usage: render.vsm frame [0|1]";
                    }
                    return std::string("OK frame=") + (renderer.IsVirtualShadowFrameEnabled() ? "1" : "0");
                }
                if (args[0] == "status") {
                    return "OK " + Internal::RendererAccess::Get(app).DescribeVirtualShadowStatus();
                }
                return "ERR usage: render.vsm selftest | layout [height] | gpu [w h] | raster [w h] | frame [0|1] | status";
            });

        registry.Register("render.shadowcasters", "<0|1> - draw shadow casters (0: shadow maps are cleared but empty; no argument: report)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) {
                    const std::string& arg = args[0];
                    if (arg != "0" && arg != "1" && !ParseOnOff(arg)) {
                        return "ERR argument must be 0 or 1";
                    }
                    Internal::RendererAccess::Get(app).SetSkipShadowCasters(arg == "0" || arg == "off");
                }
                return std::string("OK shadowCasters=") + (Internal::RendererAccess::Get(app).GetSkipShadowCasters() ? "0" : "1");
            });

        registry.Register("render.shadowalphamask", "<0|1> - clip glTF MASK casters by alphaCutoff in the raster shadow maps (0: draw them solid; no argument: report)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) {
                    const std::string& arg = args[0];
                    if (arg != "0" && arg != "1" && !ParseOnOff(arg)) {
                        return "ERR argument must be 0 or 1";
                    }
                    Internal::RendererAccess::Get(app).SetShadowAlphaMask(arg == "1" || arg == "on");
                }
                return std::string("OK shadowAlphaMask=") + (Internal::RendererAccess::Get(app).GetShadowAlphaMask() ? "1" : "0");
            });

        registry.Register("render.cull", "[gbuffer=none|back|front|material] [shadow=...] - rasterizer cull of the GBuffer / shadow-depth PSOs (material: back-cull all but doubleSided/MASK; no argument: report)",
            [&app](const std::vector<std::string>& args) -> std::string {
                using Renderer::RasterCullSelection;
                auto parseCull = [](const std::string& text, RasterCullSelection& out) {
                    if (text == "none") { out = RasterCullSelection::None; return true; }
                    if (text == "back") { out = RasterCullSelection::Back; return true; }
                    if (text == "front") { out = RasterCullSelection::Front; return true; }
                    if (text == "material") { out = RasterCullSelection::Material; return true; }
                    return false;
                };
                auto cullName = [](RasterCullSelection cull) {
                    return cull == RasterCullSelection::Back ? "back" : cull == RasterCullSelection::Front ? "front"
                         : cull == RasterCullSelection::Material ? "material" : "none";
                };
                std::map<std::string, std::string> kv;
                if (!ParseKeyValues(args, { "gbuffer", "shadow" }, kv)) {
                    return "ERR usage: render.cull [gbuffer=none|back|front|material] [shadow=none|back|front|material]";
                }
                RasterCullSelection gbuffer = Internal::RendererAccess::Get(app).GetGBufferCull();
                RasterCullSelection shadow = Internal::RendererAccess::Get(app).GetShadowCull();
                if (kv.count("gbuffer") && !parseCull(kv["gbuffer"], gbuffer)) {
                    return "ERR gbuffer must be none, back, front or material";
                }
                if (kv.count("shadow") && !parseCull(kv["shadow"], shadow)) {
                    return "ERR shadow must be none, back, front or material";
                }
                Internal::RendererAccess::Get(app).SetGBufferCull(gbuffer);
                Internal::RendererAccess::Get(app).SetShadowCull(shadow);
                return std::string("OK gbuffer=") + cullName(gbuffer) + " shadow=" + cullName(shadow);
            });

        registry.Register("render.prepass", "<0|1> - depth-only prepass, then the GBuffer with an EQUAL depth test (DX12 vertex path; no argument: report)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!args.empty()) {
                    const std::optional<bool> on = args[0] == "1" ? std::optional<bool>(true)
                                                 : args[0] == "0" ? std::optional<bool>(false) : ParseOnOff(args[0]);
                    if (!on) {
                        return "ERR argument must be 0 or 1";
                    }
                    if (*on && !Internal::RendererAccess::Get(app).IsDepthPrepassAvailable()) {
                        return "ERR depth prepass PSOs are not available on this backend";
                    }
                    Internal::RendererAccess::Get(app).SetDepthPrepass(*on);
                }
                return std::string("OK prepass=") + (Internal::RendererAccess::Get(app).GetDepthPrepass() ? "1" : "0");
            });

        registry.Register("render.passes", "[list] | seq | seq remove|add <RenderPassType> - registered pass tags in execution "
            "order (list), the pass sequence (seq), or drop / restore one sequence entry like the PBRApp pass builder checkbox",
            [&app](const std::vector<std::string>& args) -> std::string {
                using PassType = ApplicationCore::RenderPassType;
                // Same order as PBRApp's kRenderPassBuilderUIEntries, so add/remove rebuild the sequence as its checkboxes do.
                static const std::pair<PassType, const char*> kPasses[] = {
                    {PassType::Shadow, "Shadow"}, {PassType::OpaqueGBuffer, "OpaqueGBuffer"},
                    {PassType::RuntimeAO, "RuntimeAO"}, {PassType::RuntimeAOBlur, "RuntimeAOBlur"},
                    {PassType::Lighting, "Lighting"}, {PassType::ToonOutline, "ToonOutline"},
                    {PassType::ScreenSpaceReflection, "ScreenSpaceReflection"},
                    {PassType::ScreenSpaceReflectionComposite, "ScreenSpaceReflectionComposite"},
                    {PassType::SoftwareReflection, "SoftwareReflection"},
                    {PassType::SoftwareReflectionComposite, "SoftwareReflectionComposite"},
                    {PassType::Skybox, "Skybox"}, {PassType::ProceduralSky, "ProceduralSky"},
                    {PassType::TransparentBackfaceDistance, "TransparentBackfaceDistance"},
                    {PassType::TransparentSceneColorCopy, "TransparentSceneColorCopy"},
                    {PassType::TransparentLighting, "TransparentLighting"},
                    {PassType::TransparentComposite, "TransparentComposite"}, {PassType::PostProcess, "PostProcess"},
                };
                const auto formatSeq = [&]() {
                    std::string out;
                    for (PassType type : app.GetRenderPassSequence()) {
                        const char* name = "Unknown";
                        for (const auto& [t, n] : kPasses) {
                            if (t == type) {
                                name = n;
                            }
                        }
                        out += (out.empty() ? "" : ",") + std::string(name);
                    }
                    return out;
                };

                if (args.empty() || args[0] == "list") {
                    const std::vector<std::string> tags = app.GetRenderPassTags();
                    std::string joined;
                    for (const std::string& tag : tags) {
                        joined += (joined.empty() ? "" : ",") + tag;
                    }
                    return "OK passes=" + std::to_string(tags.size()) + " tags=" + joined;
                }
                if (args[0] != "seq") {
                    return "ERR usage: render.passes [list] | seq | seq remove|add <RenderPassType>";
                }
                if (args.size() == 1) {
                    return "OK seq=" + formatSeq();
                }
                if (args.size() != 3 || (args[1] != "remove" && args[1] != "add")) {
                    return "ERR usage: render.passes seq remove|add <RenderPassType>";
                }
                const auto target = std::find_if(std::begin(kPasses), std::end(kPasses),
                                                 [&](const auto& entry) { return args[2] == entry.second; });
                if (target == std::end(kPasses)) {
                    return "ERR unknown pass type '" + args[2] + "'";
                }
                const bool add = args[1] == "add";
                if (!add && target->first == PassType::OpaqueGBuffer) {
                    return "ERR OpaqueGBuffer is required";
                }
                const std::vector<PassType> current = app.GetRenderPassSequence();
                // Empty when the sequence names a pass this backend lacks (RenderPassRegistry::SetRenderPassSequence);
                // rebuilding from it would keep only OpaqueGBuffer and the target.
                if (current.empty()) {
                    return "ERR the pass sequence is unknown (a pass is missing on this backend)";
                }
                std::vector<PassType> next;
                for (const auto& [type, name] : kPasses) {
                    const bool inCurrent = std::find(current.begin(), current.end(), type) != current.end();
                    const bool keep = type == target->first ? add : (inCurrent || type == PassType::OpaqueGBuffer);
                    if (keep) {
                        next.push_back(type);
                    }
                }
                app.SetRenderPassSequence(next);
                return "OK seq=" + formatSeq();
            });

        registry.Register("render.meshheap", "[upload|default] - heap of the static mesh vertex/index buffers, re-uploads "
            "the scene (default = GpuOnly, the DX12 default; dynamicVertices meshes keep CpuToGpu vertex buffers for "
            "UpdateStaticMeshVertices; upload = CpuToGpu, the old heap; no argument: report)",
            [&app](const std::vector<std::string>& args) -> std::string {
                MeshBuffer& meshes = Internal::RendererAccess::Get(app).GetMeshBuffer();
                if (!args.empty()) {
                    if (args[0] != "upload" && args[0] != "default") {
                        return "ERR argument must be upload or default";
                    }
                    const RhiMemoryUsage memory = args[0] == "default" ? RhiMemoryUsage::GpuOnly : RhiMemoryUsage::CpuToGpu;
                    if (memory != meshes.GetBufferMemory()) {
                        meshes.SetBufferMemory(memory);
                        app.InvalidateRenderObjects();
                    }
                }
                return std::string("OK meshheap=") + (meshes.GetBufferMemory() == RhiMemoryUsage::GpuOnly ? "default" : "upload");
            });

        registry.Register("render.fog",
            "[on|off] [froxel|march] [density= falloff= base= albedo= g= dist= steps= sun= ambient=r,g,b shadows=0|1 "
            "noise=0..1 temporal=0|1 blend= reject=0|1 local= localshadows=0|1 cull=0|1] | status | haze [on|off] [density= "
            "rate= tau= noise= height= base= cell= res= layers=] - height fog lit by the sun through "
            "the CSM; froxel = 160x90x64 volume (VF-1b, temporal reprojection VF-1c, history clamp reject VF-1c-2), march = "
            "per-pixel ray march (VF-1a); local = point/spot scatter (VF-2), localshadows = their shadow maps (VF-2b), cull = per froxel column light list (VF-2c); "
            "haze = 3D density around the camera carried by smoke.wind / fluid.wind / the voxel wind (FG-2, res x layers x res cells of cell m)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!app.IsRendererReady()) {
                    return "ERR renderer not ready";
                }
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty() && args[0] == "haze") {
                    return RunFogHazeCommand(renderer, std::vector<std::string>(args.begin() + 1, args.end()));
                }
                VolumetricFogSettings fog = renderer.GetVolumetricFogSettings();
                std::vector<std::string> keyValues;
                for (const std::string& arg : args) {
                    if (arg == "status") {
                        continue;
                    }
                    if (const auto onOff = ParseOnOff(arg)) {
                        fog.enabled = *onOff;
                    } else if (arg == "froxel" || arg == "march") {
                        fog.froxel = arg == "froxel";
                    } else {
                        keyValues.push_back(arg);
                    }
                }
                std::map<std::string, std::string> kv;
                if (!ParseKeyValues(keyValues, { "density", "falloff", "base", "albedo", "g", "dist", "steps", "sun",
                                                 "ambient", "shadows", "noise", "temporal", "blend", "reject", "local",
                                                 "localshadows", "cull" }, kv)) {
                    return "ERR unknown argument";
                }
                for (const auto& [key, text] : kv) {
                    if (key == "ambient") {
                        if (!ParseFloat3(text, fog.ambient)) {
                            return "ERR ambient= needs r,g,b";
                        }
                        continue;
                    }
                    const auto value = ParseFloat(text);
                    if (!value) {
                        return "ERR " + key + "= needs a number";
                    }
                    if (key == "density") fog.density = std::max(*value, 0.0f);
                    else if (key == "falloff") fog.heightFalloff = std::max(*value, 0.0f);
                    else if (key == "base") fog.baseHeight = *value;
                    else if (key == "albedo") fog.albedo = std::clamp(*value, 0.0f, 1.0f);
                    else if (key == "g") fog.anisotropy = std::clamp(*value, -0.95f, 0.95f);
                    else if (key == "dist") fog.maxDistance = std::max(*value, 1.0f);
                    else if (key == "steps") fog.steps = std::clamp(*value, 1.0f, 256.0f);
                    else if (key == "sun") fog.sunScale = std::max(*value, 0.0f);
                    else if (key == "shadows") fog.shadows = *value != 0.0f;
                    else if (key == "noise") fog.noise = std::clamp(*value, 0.0f, 1.0f);
                    else if (key == "temporal") fog.temporal = *value != 0.0f;
                    else if (key == "blend") fog.temporalBlend = std::clamp(*value, 0.001f, 1.0f);
                    else if (key == "reject") fog.historyReject = *value != 0.0f;
                    else if (key == "local") fog.localLights = std::max(*value, 0.0f);
                    else if (key == "localshadows") fog.localShadows = *value != 0.0f;
                    else if (key == "cull") fog.lightCulling = *value != 0.0f;
                }
                renderer.SetVolumetricFogSettings(fog);
                return std::string("OK enabled=") + (fog.enabled ? "1" : "0")
                     + " mode=" + (fog.froxel ? "froxel" : "march") + " temporal=" + (fog.temporal ? "1" : "0")
                     + " blend=" + FormatFloat(fog.temporalBlend) + " reject=" + (fog.historyReject ? "1" : "0")
                     + " local=" + FormatFloat(fog.localLights) + " localshadows=" + (fog.localShadows ? "1" : "0")
                     + " cull=" + (fog.lightCulling ? "1" : "0")
                     + " noise=" + FormatFloat(fog.noise)
                     + " density=" + FormatFloat(fog.density) + " falloff=" + FormatFloat(fog.heightFalloff)
                     + " base=" + FormatFloat(fog.baseHeight) + " albedo=" + FormatFloat(fog.albedo)
                     + " g=" + FormatFloat(fog.anisotropy) + " dist=" + FormatFloat(fog.maxDistance)
                     + " steps=" + FormatFloat(fog.steps) + " sun=" + FormatFloat(fog.sunScale)
                     + " ambient=" + FormatFloat(fog.ambient[0]) + "," + FormatFloat(fog.ambient[1]) + ","
                     + FormatFloat(fog.ambient[2]) + " shadows=" + (fog.shadows ? "1" : "0");
            });

        registry.Register("render.aerial",
            "[on|off] [scale= start= max=] | status - aerial perspective of the GPU sky atmosphere (AP-1, Hillaire 2020 "
            "froxel volume 32^3); scale = atmosphere km per scene km (1 = physical), start/max in km. Needs the atmosphere "
            "sky (CinemaApp day cycle)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!app.IsRendererReady()) {
                    return "ERR renderer not ready";
                }
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                AerialPerspectiveSettings aerial = renderer.GetAerialPerspectiveSettings();
                std::vector<std::string> keyValues;
                for (const std::string& arg : args) {
                    if (arg == "status") {
                        continue;
                    }
                    if (const auto onOff = ParseOnOff(arg)) {
                        aerial.enabled = *onOff;
                    } else {
                        keyValues.push_back(arg);
                    }
                }
                std::map<std::string, std::string> kv;
                if (!ParseKeyValues(keyValues, { "scale", "start", "max" }, kv)) {
                    return "ERR unknown argument";
                }
                for (const auto& [key, text] : kv) {
                    const auto value = ParseFloat(text);
                    if (!value) {
                        return "ERR " + key + "= needs a number";
                    }
                    if (key == "scale") aerial.distanceScale = std::max(*value, 0.0f);
                    else if (key == "start") aerial.startKm = std::max(*value, 0.0f);
                    else if (key == "max") aerial.maxKm = std::clamp(*value, 0.1f, 1000.0f);
                }
                renderer.SetAerialPerspectiveSettings(aerial);
                return std::string("OK enabled=") + (aerial.enabled ? "1" : "0")
                     + " atmosphere=" + (renderer.GetAtmosphereSky().enabled ? "1" : "0")
                     + " active=" + (renderer.IsAerialPerspectiveActive() ? "1" : "0")
                     + " scale=" + FormatFloat(aerial.distanceScale) + " start=" + FormatFloat(aerial.startKm)
                     + " max=" + FormatFloat(aerial.maxKm);
            });

        registry.Register("render.cloud",
            "[on|off] [hash|texture] [cover= density= base= top= wind= shape= detail= weather= erosion=] "
            "[ms=1..4 fade=<m> temporal=0|1 ambient=0|1 ambientscale=] | status | "
            "selftest - volumetric clouds; texture = baked Nubis noise (CL-1), hash = the old per-sample noise; "
            "shape/detail/weather are tile sizes in metres; texture mode only: ms = sun scattering octaves (1 = off), "
            "fade = march end / distance fade in metres (0 = off), temporal = IGN offset per frame (for TAA), "
            "ambient = top/base ambient from the environment SH or render.skyambient (0 = the old constant)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!app.IsRendererReady()) {
                    return "ERR renderer not ready";
                }
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty() && args[0] == "selftest") {
                    std::string report;
                    Renderer::Clouds::RunCloudNoiseSelfTest(report);
                    return report;
                }
                VolumetricCloudRenderPass* pass = renderer.GetVolumetricCloudRenderPass();
                if (pass == nullptr) {
                    return "ERR no volumetric cloud pass";
                }
                CloudNoiseShapeSettings shape = pass->GetNoiseShape();
                CloudLightingSettings lighting = pass->GetLighting();
                std::vector<std::string> keyValues;
                for (const std::string& arg : args) {
                    if (arg == "status") {
                        continue;
                    }
                    if (const auto onOff = ParseOnOff(arg)) {
                        renderer.SetVolumetricCloudEnabled(*onOff);
                    } else if (arg == "hash") {
                        pass->SetNoiseMode(CloudNoiseMode::Hash);
                    } else if (arg == "texture") {
                        pass->SetNoiseMode(CloudNoiseMode::Texture);
                    } else {
                        keyValues.push_back(arg);
                    }
                }
                std::map<std::string, std::string> kv;
                if (!ParseKeyValues(keyValues, { "cover", "density", "base", "top", "wind", "shape", "detail",
                                                 "weather", "erosion", "ms", "fade", "temporal", "ambient",
                                                 "ambientscale" }, kv)) {
                    return "ERR unknown argument";
                }
                for (const auto& [key, text] : kv) {
                    const auto value = ParseFiniteFloat(text);
                    if (!value) {
                        return "ERR " + key + "= needs a finite number";
                    }
                    const bool isFlag = key == "temporal" || key == "ambient";
                    if (isFlag && *value != 0.0f && *value != 1.0f) return "ERR " + key + "= must be 0 or 1";
                    if (key == "ms" && (*value < 1.0f || *value > 4.0f || *value != std::floor(*value))) {
                        return "ERR ms= must be 1..4";
                    }
                    if ((key == "fade" || key == "ambientscale") && *value < 0.0f) return "ERR " + key + "= must be >= 0";
                    if (key == "ms") lighting.octaves = static_cast<uint32_t>(*value);
                    else if (key == "fade") lighting.fadeMetres = *value;
                    else if (key == "temporal") lighting.temporalJitter = *value != 0.0f;
                    else if (key == "ambient") lighting.skyAmbient = *value != 0.0f;
                    else if (key == "ambientscale") lighting.ambientScale = *value;
                    else if (key == "cover") renderer.SetCloudCover(*value);
                    else if (key == "density") renderer.SetCloudDensity(*value);
                    else if (key == "base") renderer.SetCloudBaseAlt(*value);
                    else if (key == "top") renderer.SetCloudTopAlt(*value);
                    else if (key == "wind") renderer.SetCloudWindSpeed(*value);
                    else if (*value <= 0.0f && key != "erosion") return "ERR " + key + "= must be > 0";
                    else if (key == "shape") shape.shapeTileMetres = *value;
                    else if (key == "detail") shape.detailTileMetres = *value;
                    else if (key == "weather") shape.weatherTileMetres = *value;
                    else if (key == "erosion") shape.erosion = *value;
                }
                pass->SetNoiseShape(shape);
                pass->SetLighting(lighting);
                const Renderer::Clouds::CloudNoiseTextures& noise = pass->GetNoiseTextures();
                const char* ambientSource = "const";
                if (pass->GetLastAmbientSource() == CloudAmbientSource::EnvironmentSh) ambientSource = "sh";
                else if (pass->GetLastAmbientSource() == CloudAmbientSource::Hemisphere) ambientSource = "hemisphere";
                const float* ambientTop = pass->GetLastAmbientTop();
                const float* ambientBottom = pass->GetLastAmbientBottom();
                return std::string("OK enabled=") + (renderer.GetVolumetricCloudEnabled() ? "1" : "0")
                     + " mode=" + (pass->GetNoiseMode() == CloudNoiseMode::Texture ? "texture" : "hash")
                     + " drawnWithTextures=" + (pass->UsedTextureNoiseLastFrame() ? "1" : "0")
                     + " table=" + (noise.IsInitialized() ? "1" : "0")
                     + " baking=" + (noise.IsBaking() ? "1" : "0") + " ready=" + (noise.IsReady() ? "1" : "0")
                     + " bakeMs=" + FormatFloat(static_cast<float>(noise.GetBakeMs()))
                     + " uploadMs=" + FormatFloat(static_cast<float>(noise.GetUploadMs()))
                     + " sizes=" + std::to_string(noise.GetShapeSize()) + "/" + std::to_string(noise.GetDetailSize())
                     + "/" + std::to_string(noise.GetWeatherSize())
                     + (noise.GetLastError().empty() ? "" : " error=" + noise.GetLastError())
                     + " cover=" + FormatFloat(renderer.GetCloudCover()) + " density=" + FormatFloat(renderer.GetCloudDensity())
                     + " base=" + FormatFloat(renderer.GetCloudBaseAlt()) + " top=" + FormatFloat(renderer.GetCloudTopAlt())
                     + " wind=" + FormatFloat(renderer.GetCloudWindSpeed())
                     + " shape=" + FormatFloat(shape.shapeTileMetres) + " detail=" + FormatFloat(shape.detailTileMetres)
                     + " weather=" + FormatFloat(shape.weatherTileMetres) + " erosion=" + FormatFloat(shape.erosion)
                     + " ms=" + std::to_string(lighting.octaves) + " fade=" + FormatFloat(lighting.fadeMetres)
                     + " temporal=" + (lighting.temporalJitter ? "1" : "0") + " ambient=" + (lighting.skyAmbient ? "1" : "0")
                     + " ambientscale=" + FormatFloat(lighting.ambientScale) + " ambientSource=" + ambientSource
                     + " ambientTop=" + FormatFloat(ambientTop[0]) + "," + FormatFloat(ambientTop[1]) + ","
                     + FormatFloat(ambientTop[2]) + " ambientBottom=" + FormatFloat(ambientBottom[0]) + ","
                     + FormatFloat(ambientBottom[1]) + "," + FormatFloat(ambientBottom[2]);
            });

        registry.Register("render.skyambient",
            "[intensity] [sky=r,g,b] [ground=r,g,b] [spec=0|1] [vis=0|1] [min=0..1] - sky ambient: diffuse sky light from the environment SH (else a "
            "sky/ground hemisphere) scaled by AO, used while GI is off and IBL is 0; spec = also the environment specular "
            "from it; vis = x the sky visibility of a finished GI probe bake, floored at min; 0 = off (no argument: report)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (!app.IsRendererReady()) {
                    return "ERR renderer not ready";
                }
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                float sky[3] = { renderer.GetSkyAmbientSkyColor()[0], renderer.GetSkyAmbientSkyColor()[1],
                                 renderer.GetSkyAmbientSkyColor()[2] };
                float ground[3] = { renderer.GetSkyAmbientGroundColor()[0], renderer.GetSkyAmbientGroundColor()[1],
                                    renderer.GetSkyAmbientGroundColor()[2] };
                for (const std::string& arg : args) {
                    if (arg.rfind("sky=", 0) == 0) {
                        if (!ParseFloat3(arg.substr(4), sky)) {
                            return "ERR sky= needs r,g,b";
                        }
                    } else if (arg.rfind("ground=", 0) == 0) {
                        if (!ParseFloat3(arg.substr(7), ground)) {
                            return "ERR ground= needs r,g,b";
                        }
                    } else if (arg.rfind("spec=", 0) == 0) {
                        const std::string v = arg.substr(5);
                        if (v != "0" && v != "1") {
                            return "ERR spec=0|1";
                        }
                        renderer.SetSkyAmbientSpecular(v == "1");
                    } else if (arg.rfind("vis=", 0) == 0) {
                        const std::string v = arg.substr(4);
                        if (v != "0" && v != "1") {
                            return "ERR vis=0|1";
                        }
                        renderer.SetSkyAmbientProbeVisibility(v == "1");
                    } else if (arg.rfind("min=", 0) == 0) {
                        const auto value = ParseFiniteFloat(arg.substr(4));
                        if (!value || *value < 0.0f || *value > 1.0f) {
                            return "ERR min=<0..1>";
                        }
                        renderer.SetSkyAmbientProbeVisibilityMin(*value);
                    } else {
                        const auto value = ParseFloat(arg);
                        if (!value) {
                            return "ERR unknown argument: " + arg;
                        }
                        app.SetSkyAmbientIntensity(*value);
                    }
                }
                renderer.SetSkyAmbientColors(sky, ground);
                return "OK skyAmbient=" + FormatFloat(app.GetSkyAmbientIntensity())
                     + " sky=" + FormatFloat(sky[0]) + "," + FormatFloat(sky[1]) + "," + FormatFloat(sky[2])
                     + " ground=" + FormatFloat(ground[0]) + "," + FormatFloat(ground[1]) + "," + FormatFloat(ground[2])
                     + " spec=" + (renderer.GetSkyAmbientSpecular() ? "1" : "0")
                     + " vis=" + (renderer.GetSkyAmbientProbeVisibility() ? "1" : "0")
                     + " min=" + FormatFloat(renderer.GetSkyAmbientProbeVisibilityMin())
                     + " envSh=" + (renderer.HasEnvironmentDiffuseSh() ? "1" : "0")
                     + " iblIntensity=" + FormatFloat(app.GetIblIntensity());
            });

        registry.Register("render.ibl", "<f> - set IBL intensity (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "OK iblIntensity=" + FormatFloat(app.GetIblIntensity());
                }
                const auto value = ParseFloat(args[0]);
                if (!value) {
                    return "ERR argument must be a number";
                }
                app.SetIblIntensity(*value);
                return "OK iblIntensity=" + FormatFloat(app.GetIblIntensity());
            });

        // Uses the internal renderer access path, matching
        // render.shadowdistance above: the value lives on the probe grid, and adding a
        // pass-through pair to ApplicationCore for it would buy nothing.
        //
        // Doubles as the way to tell GI apart from the other indirect terms: DeferredLighting_PS
        // picks the probe branch whenever GI is enabled, so iblIntensity cannot be used to
        // isolate it. Setting this to 0 zeroes g_giIntensity, the final multiplier in
        // GI_SampleProbeGrid (GI_Common.hlsli), and whatever brightness survives is not GI.
        registry.Register("render.gi", "<f> | on | off | sky=<scale> | bounce [passes] [gain=g] | backface reject|twosided|classify | classify <share>|off | bias <share> | relocate <passes> | probes 0|1 [radius=r] -set GI probe intensity, enable/disable the probes (off = sky ambient takes over; on turns SSR/SWRT reflections off), the multi-bounce bake, or the probe sphere debug draw (next bake; no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                static constexpr const char* kBackfaceNames[3] = { "reject", "twosided", "classify" };
                const auto report = [&renderer]() {
                    return "OK giIntensity=" + FormatFloat(renderer.GetGIIntensity())
                         + " giEnabled=" + (renderer.GetGIEnabled() ? "1" : "0")
                         + " bouncePasses=" + std::to_string(renderer.GetGIBouncePasses())
                         + " bounceGain=" + FormatFloat(renderer.GetGIBounceGain())
                         + " bakePass=" + std::to_string(renderer.GetGIBakePass())
                         + " backface=" + kBackfaceNames[renderer.GetGIBackfaceMode()]
                         + " classify=" + FormatFloat(renderer.GetGIBackfaceThreshold())
                         + " bias=" + FormatFloat(renderer.GetGINormalBias())
                         + " relocate=" + std::to_string(renderer.GetGIRelocationPasses())
                         + " sky=" + FormatFloat(renderer.GetGISkyRadianceScale());
                };
                if (args.empty()) {
                    return report();
                }
                // Probe-ray miss radiance = procedural sky x this scale (SA-3c). Next bake.
                if (args.size() == 1 && args[0].rfind("sky=", 0) == 0) {
                    const auto s = ParseFloat(args[0].substr(4));
                    if (!s || *s < 0.0f) {
                        return "ERR sky=<scale >= 0>";
                    }
                    renderer.SetGISkyRadianceScale(*s);
                    return report();
                }
                if (args[0] == "backface" && args.size() == 2) {
                    for (uint32_t mode = 0; mode < 3u; ++mode) {
                        if (args[1] == kBackfaceNames[mode]) {
                            renderer.SetGIBackfaceMode(mode);
                            return report();
                        }
                    }
                    return "ERR backface reject|twosided|classify";
                }
                // Probe classification threshold (back-face share above which a probe is left out;
                // 1 = off, default 0.25 as RTXGI). Takes effect without a rebake.
                if (args[0] == "classify" && args.size() == 2) {
                    const auto t = args[1] == "off" ? std::optional<float>(1.0f) : ParseFloat(args[1]);
                    if (!t || *t <= 0.0f) {
                        return "ERR classify <share 0..1> | off";
                    }
                    renderer.SetGIBackfaceThreshold(*t);
                    return report();
                }
                // Normal offset of the probe lookup as a share of the smallest spacing (default 0.25).
                // Takes effect without a rebake.
                if (args[0] == "bias" && args.size() == 2) {
                    const auto b = ParseFloat(args[1]);
                    if (!b || !std::isfinite(*b) || *b < 0.0f || *b > 2.0f) {
                        return "ERR bias <share of min spacing 0..2>";
                    }
                    renderer.SetGINormalBias(*b);
                    return report();
                }
                // Probe relocation passes before the next bake (default 2, 0 = off: probes stay on the grid).
                if (args[0] == "relocate" && args.size() == 2) {
                    const auto n = ParseInt(args[1]);
                    if (!n || *n < 0 || *n > 8) {
                        return "ERR relocate <passes 0..8>";
                    }
                    renderer.SetGIRelocationPasses(static_cast<uint32_t>(*n));
                    return report();
                }
                if (args[0] == "bounce") {
                    uint32_t passes = renderer.GetGIBouncePasses();
                    float gain = renderer.GetGIBounceGain();
                    for (size_t i = 1; i < args.size(); ++i) {
                        if (args[i].rfind("gain=", 0) == 0) {
                            const auto g = ParseFloat(args[i].substr(5));
                            if (!g) {
                                return "ERR gain must be a number";
                            }
                            gain = *g;
                        } else {
                            const auto n = ParseInt(args[i]);
                            if (!n || *n < 1) {
                                return "ERR passes must be an integer >= 1";
                            }
                            passes = static_cast<uint32_t>(*n);
                        }
                    }
                    renderer.SetGIBounce(passes, gain);
                    return report();
                }
                if (args[0] == "on" || args[0] == "off") {
                    renderer.SetGIEnabled(args[0] == "on");
                    return report();
                }
                // Same switch as PBRApp's "Show probe spheres" checkbox (DebugProbeGrid pass).
                if (args[0] == "probes" && (args.size() == 2 || args.size() == 3)) {
                    const auto on = args[1] == "1" ? std::optional<bool>(true)
                                  : args[1] == "0" ? std::optional<bool>(false) : ParseOnOff(args[1]);
                    if (!on) {
                        return "ERR probes 0|1 [radius=r]";
                    }
                    if (args.size() == 3) {
                        if (args[2].rfind("radius=", 0) != 0) {
                            return "ERR probes 0|1 [radius=r]";
                        }
                        const auto r = ParseFloat(args[2].substr(7));
                        if (!r || *r <= 0.0f) {
                            return "ERR radius must be a number > 0";
                        }
                        app.SetDebugProbeRadius(*r);
                    }
                    app.SetDebugProbeGridEnabled(*on);
                    return report() + " probes=" + (app.GetDebugProbeGridEnabled() ? "1" : "0")
                         + " probeRadius=" + FormatFloat(app.GetDebugProbeRadius());
                }
                const auto value = ParseFloat(args[0]);
                if (!value) {
                    return "ERR argument must be a number";
                }
                renderer.SetGIIntensity(*value);
                return report();
            });

        registry.Register("render.lightfalloff", "[linear|smooth|physical] - point/spot light distance falloff (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                using Falloff = RendererEnums::PunctualLightFalloff;
                RenderEngine& renderer = Internal::RendererAccess::Get(app);

                const auto falloffName = [](Falloff f) -> const char* {
                    switch (f) {
                        case Falloff::LinearSquared: return "linear";
                        case Falloff::SmoothWindow:  return "smooth";
                        default:                     return "physical";
                    }
                };

                if (args.empty()) {
                    return std::string("OK lightFalloff=") + falloffName(renderer.GetPunctualLightFalloff());
                }

                const std::string name = ToLower(args[0]);
                Falloff falloff = Falloff::InverseSquare;
                if (name == "linear" || name == "0")        { falloff = Falloff::LinearSquared; }
                else if (name == "smooth" || name == "1")   { falloff = Falloff::SmoothWindow; }
                else if (name == "physical" || name == "2") { falloff = Falloff::InverseSquare; }
                else { return "ERR falloff must be linear|smooth|physical (or 0|1|2)"; }
                renderer.SetPunctualLightFalloff(falloff);
                return std::string("OK lightFalloff=") + falloffName(renderer.GetPunctualLightFalloff());
            });

        // Task 20261204-local-shadow-atlas: A/B for the local shadow atlas (LightSystemShadow.cpp PlanLocalShadows).
        // off = the old caps (8 spots / 4 points) at the largest tile, for comparison; selftest = packing checks.
        registry.Register("render.localshadowatlas", "[on|off|selftest] - spot/point shadows in one atlas with per-light tile sizes (no argument: report stats)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const std::string name = args.empty() ? std::string() : ToLower(args[0]);
                if (name == "selftest") {
                    std::string report;
                    const bool passed = Renderer::Scene::LocalShadowAtlas::SelfTest(report);
                    return (passed ? "OK " : "ERR ") + report;
                }
                if (name == "on" || name == "1")        { renderer.SetLocalShadowAtlasEnabled(true); }
                else if (name == "off" || name == "0")  { renderer.SetLocalShadowAtlasEnabled(false); }
                else if (!name.empty())                 { return "ERR argument must be on|off|selftest"; }
                // Stats are from the last frame, so they follow a toggle one frame later.
                const auto stats = renderer.GetLocalShadowAtlasStats();
                char line[320];
                std::snprintf(line, sizeof(line),
                              "OK localShadowAtlas=%s spots=%u/%u points=%u/%u overCap=%u dropped=%u shrinkSteps=%u minTile=%u maxTile=%u",
                              renderer.IsLocalShadowAtlasEnabled() ? "on" : "off",
                              stats.spotShadowed, stats.spotCandidates, stats.pointShadowed, stats.pointCandidates,
                              stats.overCap, stats.dropped, stats.shrinkSteps, stats.minTile, stats.maxTile);
                return line;
            });

        // Task 20260825-todo189: A/B for the spot / point shadow slot choice (LightSystemShadow.cpp
        // PlanLocalShadows). order = the first lights of the list, as before the task.
        registry.Register("render.localshadowslots", "[importance|order] - which spot/point lights get the shadow slots (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                using Mode = Renderer::LightSystem::LocalShadowSlotMode;
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const auto report = [&renderer]() {
                    return std::string("OK localShadowSlots=")
                         + (renderer.GetLocalShadowSlotMode() == Mode::InOrder ? "order" : "importance");
                };
                if (args.empty()) {
                    return report();
                }
                const std::string name = ToLower(args[0]);
                if (name == "importance")  { renderer.SetLocalShadowSlotMode(Mode::ByImportance); }
                else if (name == "order")  { renderer.SetLocalShadowSlotMode(Mode::InOrder); }
                else { return "ERR mode must be importance|order"; }
                return report();
            });

        // Task 20261030-todo045 P2: PCSS on the directional cascades. The angle is the light's angular
        // diameter in degrees (0.5357 = the sun, UE's default Source Angle); 0 keeps the fixed-radius PCF.
        registry.Register("render.shadowsourceangle", "<deg> - directional light angular diameter for PCSS soft shadows, 0 = fixed PCF (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    const auto value = ParseFloat(args[0]);
                    if (!value || !(*value >= 0.0f && *value <= 20.0f)) {
                        return "ERR usage: render.shadowsourceangle <deg 0..20>";
                    }
                    renderer.SetDirectionalSourceAngleDegrees(*value);
                }
                return "OK shadowSourceAngle=" + FormatFloat(renderer.GetDirectionalSourceAngleDegrees());
            });

        // Task 20260829-todo144: directional cascades as the 4096^2 x4 array (0, default) or one atlas
        // with the far two at 2048^2 (1). DX12 only; VSM modes stay on the array. The texture is
        // rebuilt before the next frame, so `texture=` shows the switch from the following query on.
        // `plan=` is ShadowMapManager::ComputeCascadeRects for the wanted layout (x,y,size,slice).
        registry.Register("render.shadowatlas", "[0|1] - directional shadow cascades as array (0) or atlas with half-size far cascades (1) (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                using Layout = Renderer::ShadowMapManager::DirectionalShadowLayout;
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    if (args[0] == "1")      { renderer.SetDirectionalShadowAtlasRequested(true); }
                    else if (args[0] == "0") { renderer.SetDirectionalShadowAtlasRequested(false); }
                    else { return "ERR value must be 0|1"; }
                }
                const Renderer::ShadowMapManager& manager = renderer.GetDirectionalShadowMapManager();
                const Layout wanted = renderer.GetWantedDirectionalShadowLayout();
                Renderer::ShadowMapManager::CascadeRect plan[Renderer::ShadowMapManager::kDirectionalCascadeCount];
                uint32_t planWidth = 0;
                uint32_t planHeight = 0;
                Renderer::ShadowMapManager::ComputeCascadeRects(wanted, manager.GetShadowMapSize(), plan, planWidth, planHeight);
                const uint32_t planSlices = (wanted == Layout::Atlas) ? 1u : Renderer::ShadowMapManager::kDirectionalCascadeCount;
                const uint64_t planBytes = static_cast<uint64_t>(planWidth) * planHeight * planSlices * sizeof(float);
                const auto layoutName = [](Layout l) { return l == Layout::Atlas ? "atlas" : "array"; };
                std::ostringstream out;
                out << "OK shadowAtlas=" << (renderer.GetDirectionalShadowAtlasRequested() ? 1 : 0)
                    << " wanted=" << layoutName(wanted)
                    << " planSize=" << planWidth << "x" << planHeight << "x" << planSlices
                    << " planMiB=" << (planBytes / (1024ull * 1024ull))
                    << " plan=";
                for (uint32_t c = 0; c < Renderer::ShadowMapManager::kDirectionalCascadeCount; ++c) {
                    out << (c ? ";" : "") << plan[c].x << "," << plan[c].y << "," << plan[c].size << "," << plan[c].slice;
                }
                out << " texture=" << layoutName(manager.GetShadowLayout())
                    << " " << manager.GetShadowTextureWidth() << "x" << manager.GetShadowTextureHeight()
                    << " MiB=" << (manager.GetShadowTextureBytes() / (1024ull * 1024ull));
                return out.str();
            });

        // GI / SSR / SWRT / HWRT are one exclusive choice (task 20260903-todo113, GI by default).
        // A reflection method drops the probe diffuse (IBL / sky ambient take over); hwrt is the
        // whole-pipeline DXR path (same as render.path 1). none = everything off, for A/Bs.
        registry.Register("render.indirect", "[gi|ssr|swrt|hwrt|none] - the one indirect lighting method; GI probes and the reflections exclude each other (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                using Method = RendererEnums::IndirectLightingMethod;
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                static constexpr const char* kNames[] = { "none", "gi", "ssr", "swrt", "hwrt" };
                const auto report = [&]() {
                    return std::string("OK method=") + kNames[static_cast<int>(renderer.GetIndirectLightingMethod())]
                         + " gi=" + (renderer.GetGIEnabled() ? "1" : "0")
                         + " ssr=" + (renderer.GetRasterScreenSpaceReflectionEnabled() ? "1" : "0")
                         + " swrt=" + (renderer.GetRasterSoftwareRayTracedReflectionEnabled() ? "1" : "0")
                         + " path=" + std::to_string(static_cast<int>(renderer.GetRenderPathMode()));
                };
                if (args.empty()) {
                    return report();
                }
                if (args.size() != 1) {
                    return "ERR usage: render.indirect [gi|ssr|swrt|hwrt|none]";
                }
                const std::string name = ToLower(args[0]);
                for (int i = 0; i < static_cast<int>(std::size(kNames)); ++i) {
                    if (name == kNames[i]) {
                        if (!renderer.SetIndirectLightingMethod(static_cast<Method>(i))) {
                            return "ERR hwrt needs DXR support, which this device/backend lacks";
                        }
                        return report();
                    }
                }
                return "ERR usage: render.indirect [gi|ssr|swrt|hwrt|none]";
            });

        // Bake progress has to be readable directly. Judging "the bake finished" by two identical
        // screenshots is wrong: a bake that is not progressing at all produces identical frames too,
        // which is exactly how an earlier measurement mistook a stalled grid for a converged one.
        // 'continuous on' keeps the probes re-baking (EMA-blended with what they hold) so moving lights such as
        // fireworks show up in GI; a finished bake stops, so turning it on also requests a bake. In this mode a
        // pass restarts as soon as it completes, so baked= / probes= cycle instead of staying at N/N.
        registry.Register("render.gibake", "[start | continuous on|off] - GI bake progress (no argument: report; "
            "'start': reset and rebake; 'continuous on': keep re-baking so the probes follow moving lights)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    const std::string sub = ToLower(args[0]);
                    if (sub == "start" && args.size() == 1) {
                        renderer.ResetAndRebakeGI();
                    } else if (sub == "continuous" && args.size() == 2 && ParseOnOff(ToLower(args[1]))) {
                        const bool enabled = *ParseOnOff(ToLower(args[1]));
                        app.SetGIContinuousMode(enabled);
                        if (enabled && !renderer.IsGIBaking()) {
                            renderer.RequestGIBake();
                        }
                    } else {
                        return "ERR usage: render.gibake [start | continuous on|off]";
                    }
                }
                const RenderEngine::GIBakeStatus status = renderer.GetGIBakeStatus();
                return std::string("OK baked=") + (renderer.IsGIBaked() ? "1" : "0")
                     + " continuous=" + (renderer.GetGIContinuousMode() ? "1" : "0")
                     + " progress=" + FormatFloat(status.progress)
                     + " probes=" + std::to_string(status.completedProbes)
                     + "/" + std::to_string(status.totalProbes)
                     + " perStep=" + std::to_string(status.probesPerStep)
                     + " framesLeft=" + std::to_string(status.estimatedFramesRemaining)
                     + " stalled=" + std::to_string(status.stalledFrames)
                     + " phase=" + std::string(status.currentPhase);
            });

        // Probe spacing drives the trilinear interpolation banding on large flat surfaces, so
        // it needs to be reachable from a script to measure whether tightening it actually
        // reduces the banding. Setting it queues a rebake; the grid is unusable until that
        // finishes (watch the GI tab's bake status).
        registry.Register("render.giprobes", "[spacing] [budget] [box=minx,miny,minz,maxx,maxy,maxz] [margin=m] - probe grid "
            "spacing in metres, fitted to every instance or to box= (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                auto& renderer = Internal::RendererAccess::Get(app);
                const auto report = [&renderer]() {
                    auto& grid = renderer.GetProbeGrid();
                    // The whole probe buffer: SH + visibility per stored probe, plus the sparse index maps.
                    const double megabytes = static_cast<double>(grid.GetProbeDataSizeBytes()) / (1024.0 * 1024.0);
                    return "OK spacing=" + FormatFloat(grid.GetSpacingX())
                         + " grid=" + std::to_string(grid.GetCountX())
                         + "x" + std::to_string(grid.GetCountY())
                         + "x" + std::to_string(grid.GetCountZ())
                         + " probes=" + std::to_string(grid.GetTotalProbeCount())
                         + " gridProbes=" + std::to_string(grid.GetGridProbeCount())
                         + " probeMB=" + FormatFloat(static_cast<float>(megabytes));
                };
                if (args.empty()) {
                    return report();
                }
                const auto spacing = ParseFloat(args[0].find('=') == std::string::npos ? args[0] : std::string());
                if (!spacing || *spacing <= 0.0f) {
                    return "ERR usage: render.giprobes [spacing>0] [budget]";
                }
                std::uint32_t budget = 16384u;
                std::vector<std::string> positional;
                std::vector<std::string> keyArgs;
                for (const std::string& arg : args) {
                    (arg.find('=') == std::string::npos ? positional : keyArgs).push_back(arg);
                }
                std::map<std::string, std::string> kv;
                if (!ParseKeyValues(keyArgs, { "box", "margin" }, kv)) {
                    return "ERR unknown option (box= margin=)";
                }
                if (positional.size() >= 2) {
                    const auto parsed = ParseInt(positional[1]);
                    if (!parsed || *parsed <= 0) {
                        return "ERR budget must be a positive integer";
                    }
                    budget = static_cast<std::uint32_t>(*parsed);
                }
                if (kv.count("box")) {
                    std::vector<float> box;
                    std::stringstream ss(kv["box"]);
                    std::string item;
                    while (std::getline(ss, item, ',')) {
                        const auto v = ParseFloat(item);
                        if (!v) {
                            return "ERR box= needs 6 numbers";
                        }
                        box.push_back(*v);
                    }
                    if (box.size() != 6 || box[0] >= box[3] || box[1] >= box[4] || box[2] >= box[5]) {
                        return "ERR box= needs minx,miny,minz,maxx,maxy,maxz with min < max";
                    }
                    float margin = 1.0f;
                    if (kv.count("margin")) {
                        const auto m = ParseFloat(kv["margin"]);
                        if (!m || *m < 0.0f) {
                            return "ERR margin= needs a number >= 0";
                        }
                        margin = *m;
                    }
                    renderer.SetProbeGridSpacingInBox(*spacing, box.data(), box.data() + 3, margin, budget);
                } else {
                    renderer.SetProbeGridSpacing(*spacing, budget);
                }
                return report();
            });

        // On/off for the sparse probe layout (todo111), so its image can be diffed against the dense grid.
        registry.Register("render.gisparse", "[0|1] - store GI probes only near ray-tracing geometry; setting it "
            "rebuilds the probe layout and rebakes (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.size() > 1 || (args.size() == 1 && args[0] != "0" && args[0] != "1")) {
                    return "ERR usage: render.gisparse [0|1]";
                }
                if (args.size() == 1) {
                    renderer.SetGISparseProbes(args[0] == "1");
                }
                const auto& grid = renderer.GetProbeGrid();
                return std::string("OK sparse=") + (renderer.GetGISparseProbes() ? "1" : "0")
                     + " probes=" + std::to_string(grid.GetTotalProbeCount())
                     + " gridProbes=" + std::to_string(grid.GetGridProbeCount())
                     + " probeMB=" + FormatFloat(static_cast<float>(grid.GetProbeDataSizeBytes() / (1024.0 * 1024.0)));
            });

        // SWRT reflection has no runtime toggle anywhere else -- it is a RenderSettings field with
        // no UI and no command -- which made the indirect-specular double-count impossible to A/B
        // on real hardware: the bug only shows when reflections are actually running. Enabling it
        // also forces SSR and the GI probes off (Renderer::SetRasterSoftwareRayTracedReflectionEnabled,
        // render.indirect), so this one switch picks between the indirect lighting methods.
        registry.Register("render.swrtreflection", "<0|1> - enable SWRT ray-traced reflections (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (args.empty()) {
                    return std::string("OK swrtReflection=") +
                           (renderer.GetRasterSoftwareRayTracedReflectionEnabled() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.swrtreflection <0|1>";
                }
                renderer.SetRasterSoftwareRayTracedReflectionEnabled(*value != 0);
                return std::string("OK swrtReflection=") +
                       (renderer.GetRasterSoftwareRayTracedReflectionEnabled() ? "1" : "0") +
                       " gi=" + (renderer.GetGIEnabled() ? "1" : "0");
            });

        // NRD RELAX denoise of the SWRT ReSTIR reflection (task 20261107-restir-nrd-enable). active=1 once
        // the NRI/NRD integration was created on a ReSTIR reflection frame; initFailed=1 means it fell
        // back to the raw shaded result (see "[SWRT NRD]" lines in the exe log).
        registry.Register("render.swrtnrd",
            "<0|1> - NRD denoise of the SWRT ReSTIR reflection (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    const auto value = ParseInt(args[0]);
                    if (!value || (*value != 0 && *value != 1)) {
                        return "ERR usage: render.swrtnrd <0|1>";
                    }
                    renderer.SetSwrtNrdEnabled(*value != 0);
                }
                const auto& tracer = renderer.GetSoftwareRayTracer();
                return std::string("OK swrtNrd=") + (tracer.IsNrdEnabled() ? "1" : "0") +
                       " active=" + (tracer.IsNrdActive() ? "1" : "0") +
                       " initFailed=" + (tracer.HasNrdInitFailed() ? "1" : "0");
            });

        // SWRT ReSTIR DI (SwrtReSTIRLightingRenderPass): DeferredLighting shades one RIS-picked point / spot
        // light per pixel with a traced shadow ray instead of its point / spot loops. active=1 once the
        // texture has been written (one frame after enabling, and only after the SWRT BVH is ready).
        registry.Register("render.swrtrestirlighting",
            "<0|1> - SWRT ReSTIR DI for point / spot lights in deferred lighting (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    const auto value = ParseInt(args[0]);
                    if (!value || (*value != 0 && *value != 1)) {
                        return "ERR usage: render.swrtrestirlighting <0|1>";
                    }
                    renderer.SetRasterSoftwareRayTracedReSTIRLightingEnabled(*value != 0);
                }
                return std::string("OK swrtRestirLighting=") +
                       (renderer.GetRasterSoftwareRayTracedReSTIRLightingEnabled() ? "1" : "0") +
                       " active=" + (renderer.IsSwrtReSTIRLightingActive() ? "1" : "0");
            });

        // SWRT ReSTIR GI (task 20260802-todo201): DeferredLighting takes its indirect diffuse from one
        // resampled bounce per pixel instead of the GI probes / sky ambient. active=1 once written.
        registry.Register("render.restirgi",
            "[0|1] [temporal=0|1] [spatial=0..8] - SWRT ReSTIR GI indirect diffuse (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                const char* usage = "ERR usage: render.restirgi [0|1] [temporal=0|1] [spatial=0..8]";
                // Validate every argument before applying any, so an ERR leaves the state unchanged.
                std::optional<int> enabled;
                std::vector<std::string> keyValues;
                for (const std::string& arg : args) {
                    if (arg == "0" || arg == "1") {
                        enabled = arg == "1" ? 1 : 0;
                    } else {
                        keyValues.push_back(arg);
                    }
                }
                std::map<std::string, std::string> kv;
                if (!ParseKeyValues(keyValues, { "temporal", "spatial" }, kv)) {
                    return usage;
                }
                std::optional<int> temporal;
                std::optional<int> spatial;
                if (kv.count("temporal")) {
                    temporal = ParseInt(kv["temporal"]);
                    if (!temporal || (*temporal != 0 && *temporal != 1)) {
                        return usage;
                    }
                }
                if (kv.count("spatial")) {
                    spatial = ParseInt(kv["spatial"]);
                    if (!spatial || *spatial < 0 || *spatial > 8) {
                        return usage;
                    }
                }
                if (enabled) {
                    renderer.SetRasterSoftwareRayTracedReSTIRGIEnabled(*enabled != 0);
                }
                if (temporal) {
                    renderer.SetReSTIRGITemporal(*temporal != 0);
                }
                if (spatial) {
                    renderer.SetReSTIRGISpatialSamples(static_cast<uint32_t>(*spatial));
                }
                return std::string("OK restirgi=") + (renderer.GetRasterSoftwareRayTracedReSTIRGIEnabled() ? "1" : "0") +
                       " active=" + (renderer.IsSwrtReSTIRGIActive() ? "1" : "0") +
                       " temporal=" + (renderer.GetReSTIRGITemporal() ? "1" : "0") +
                       " spatial=" + std::to_string(renderer.GetReSTIRGISpatialSamples());
            });

        // 2026-11-10 (Work Hub "RT reflections flicker whenever the camera moves"): the ReSTIR path had
        // no colour history; this toggles the one added for it and its blend weights (A/B).
        registry.Register("render.swrtreflection.temporal",
            "[0|1] [alpha=A] [motion=M] - ReSTIR reflection colour history: on/off, current-frame weight "
            "while the camera is still (alpha) and while it moves (motion), 0.01..1",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                std::vector<std::string> keyValues;
                for (const std::string& arg : args) {
                    if (arg == "0" || arg == "1") {
                        renderer.SetSwrtReflectionReSTIRTemporal(arg == "1");
                    } else {
                        keyValues.push_back(arg);
                    }
                }
                std::map<std::string, std::string> kv;
                if (!ParseKeyValues(keyValues, { "alpha", "motion" }, kv)) {
                    return "ERR usage: render.swrtreflection.temporal [0|1] [alpha=A] [motion=M]";
                }
                for (const auto& [key, text] : kv) {
                    const auto value = ParseFloat(text);
                    if (!value || !(*value >= 0.01f && *value <= 1.0f)) {
                        return "ERR " + key + " must be in 0.01..1";
                    }
                    if (key == "alpha") {
                        renderer.SetSwrtReflectionTemporalAlpha(*value);
                    } else {
                        renderer.SetSwrtReflectionMotionAlpha(*value);
                    }
                }
                return std::string("OK temporal=") + (renderer.GetSwrtReflectionReSTIRTemporal() ? "1" : "0") +
                       " alpha=" + FormatFloat(renderer.GetSwrtReflectionTemporalAlpha()) +
                       " motion=" + FormatFloat(renderer.GetSwrtReflectionMotionAlpha()) +
                       " restir=" + (renderer.GetSwrtUseReSTIR() ? "1" : "0") +
                       " denoiser=" + (renderer.GetSwrtDenoiserEnabled() ? "1" : "0");
            });

        // Screen-space reflections had no command either (PBRApp UI only); added for the RP-3 A/B.
        // Enabling SSR turns SWRT reflections and the GI probes off, and vice versa (render.indirect).
        // blur= scales the roughness-dependent blur of the hit radiance (task 20260723-todo211 (c)); 0 = one tap.
        registry.Register("render.ssr", "[0|1] [blur=<f>] - enable screen-space reflections; blur scales the roughness blur, 0 = off (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                // Validate every argument before applying any, so an ERR leaves the state unchanged.
                std::optional<float> blur;
                std::optional<int> enable;
                for (const std::string& arg : args) {
                    if (arg.rfind("blur=", 0) == 0) {
                        blur = ParseFloat(arg.substr(5));
                        if (!blur || !std::isfinite(*blur) || *blur < 0.0f) {
                            return "ERR blur= needs a number >= 0";
                        }
                        continue;
                    }
                    enable = ParseInt(arg);
                    if (!enable || (*enable != 0 && *enable != 1)) {
                        return "ERR usage: render.ssr [0|1] [blur=<f>]";
                    }
                }
                if (blur) {
                    renderer.SetSSRRoughnessBlur(*blur);
                }
                if (enable) {
                    renderer.SetRasterScreenSpaceReflectionEnabled(*enable != 0);
                }
                return std::string("OK ssr=") + (renderer.GetRasterScreenSpaceReflectionEnabled() ? "1" : "0") +
                       " blur=" + FormatFloat(renderer.GetSSRRoughnessBlur()) +
                       " swrtReflection=" + (renderer.GetRasterSoftwareRayTracedReflectionEnabled() ? "1" : "0") +
                       " gi=" + (renderer.GetGIEnabled() ? "1" : "0");
            });

        // BRDF-1 (Discord 2026-11-05): approximate GGX terms for the directional light in the deferred pass.
        registry.Register("render.brdf",
            "exact | approx | vis | fresnel - directional-light specular: exact (Heitz 2014 height-correlated Smith + "
            "Schlick) or the UE4/Filament approximations (vis = Vis_SmithJointApprox / V_SmithGGXCorrelatedFast, "
            "fresnel = Karis 2013 spherical-Gaussian Schlick, approx = both) or neural (MLP trained on the exact "
            "terms, PBR_NeuralBrdf.hlsli); deferred raster path only",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    static const std::pair<const char*, uint32_t> MODES[] = {
                        { "exact", 0u }, { "vis", 1u }, { "fresnel", 2u }, { "approx", 3u }, { "neural", 16u } };
                    bool found = false;
                    for (const auto& [name, bits] : MODES) {
                        if (args[0] == name) {
                            renderer.SetDirectionalBrdfApprox(bits);
                            found = true;
                        }
                    }
                    if (!found) {
                        return "ERR usage: render.brdf exact|approx|vis|fresnel|neural";
                    }
                }
                const uint32_t bits = renderer.GetDirectionalBrdfApprox();
                return std::string("OK brdf=") + (bits == 0 ? "exact" : bits == 1 ? "vis" : bits == 2 ? "fresnel" :
                                                  bits == 3 ? "approx" : "neural") +
                       " bits=" + std::to_string(bits);
            });

        // Task 20261030-todo045 P10: Burley 2012 diffuse in place of Lambert for the directional, point and
        // spot lights (DX12 deferred / forward PBR; area lights, native backends and ray tracing stay Lambert).
        registry.Register("render.diffuse", "lambert | burley - direct-light diffuse lobe (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    if (args[0] != "lambert" && args[0] != "burley") {
                        return "ERR usage: render.diffuse lambert|burley";
                    }
                    renderer.SetDiffuseBurley(args[0] == "burley");
                }
                return std::string("OK diffuse=") + (renderer.IsDiffuseBurley() ? "burley" : "lambert");
            });

        // Task 20261030-todo045 P9 9d: glTF transmission refracted through the thickness and blurred by roughness, or the
        // older straight-through copy (DX12 forward / OIT; native backends do not draw transmission this way).
        registry.Register("render.transmission", "rough | legacy - glTF transmission model (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    if (args.size() != 1 || (args[0] != "rough" && args[0] != "legacy")) {
                        return "ERR usage: render.transmission rough|legacy";
                    }
                    renderer.SetRoughTransmission(args[0] == "rough");
                }
                return std::string("OK transmission=") + (renderer.IsRoughTransmission() ? "rough" : "legacy");
            });

        registry.Register("render.ssao",
            "[noise=0|1|2] [blur=0|1|2] [blurtol=F] [minpx=F] [temporal=0|1] [alpha=F] [ttol=F] [clamp=0|1] | old | stable"
            " - SSAO stability options (noise: white hash/tiled 4x4/IGN; blur: NDC 5x5/linear 5x5/linear 4x4 box). All 0 = old SSAO",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                SsaoStabilitySettings s = renderer.GetSsaoStability();
                for (const std::string& arg : args) {
                    if (arg == "old") {
                        s = SsaoStabilitySettings{};
                        continue;
                    }
                    if (arg == "stable") {
                        s.noise = SsaoNoiseMode::Tiled4x4;
                        s.blur = SsaoBlurMode::LinearBox4;
                        s.minRadiusPixels = 6.0f;
                        s.temporal = true;
                        continue;
                    }
                    const size_t eq = arg.find('=');
                    if (eq == std::string::npos) {
                        return "ERR expected key=value, old or stable: " + arg;
                    }
                    const std::string key = arg.substr(0, eq);
                    const auto value = ParseFloat(arg.substr(eq + 1));
                    if (!value) {
                        return "ERR bad value for " + key;
                    }
                    const int iv = static_cast<int>(*value + 0.5f);
                    if (key == "noise" && iv >= 0 && iv <= 2) s.noise = static_cast<SsaoNoiseMode>(iv);
                    else if (key == "blur" && iv >= 0 && iv <= 2) s.blur = static_cast<SsaoBlurMode>(iv);
                    else if (key == "blurtol") s.blurDepthTolerance = *value;
                    else if (key == "minpx") s.minRadiusPixels = *value;
                    else if (key == "temporal") s.temporal = iv != 0;
                    else if (key == "alpha") s.temporalAlpha = *value;
                    else if (key == "ttol") s.temporalDepthTolerance = *value;
                    else if (key == "clamp") s.temporalClamp = iv != 0;
                    else return "ERR unknown key or out of range: " + key;
                }
                if (!args.empty()) {
                    renderer.SetSsaoStability(s);
                }
                const SsaoStabilitySettings& c = renderer.GetSsaoStability();
                return "OK noise=" + std::to_string(static_cast<int>(c.noise)) +
                       " blur=" + std::to_string(static_cast<int>(c.blur)) +
                       " blurtol=" + FormatFloat(c.blurDepthTolerance) +
                       " minpx=" + FormatFloat(c.minRadiusPixels) +
                       " temporal=" + (c.temporal ? "1" : "0") +
                       " alpha=" + FormatFloat(c.temporalAlpha) +
                       " ttol=" + FormatFloat(c.temporalDepthTolerance) +
                       " clamp=" + (c.temporalClamp ? "1" : "0") +
                       " inGraph=" + (renderer.IsSsaoTemporalInGraph() ? "1" : "0");
            });

        registry.Register("render.contactshadow",
            "[blur 0|1] - directional contact shadow denoise (mask + bilateral blur); 0 = old inline march",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    if (args.size() != 2 || args[0] != "blur" || (args[1] != "0" && args[1] != "1")) {
                        return "ERR usage: render.contactshadow [blur 0|1]";
                    }
                    renderer.SetContactShadowBlurEnabled(args[1] == "1");
                }
                return std::string("OK blur=") + (renderer.GetContactShadowBlurEnabled() ? "1" : "0") +
                       " active=" + (renderer.IsContactShadowMaskActive() ? "1" : "0");
            });

        registry.Register("render.ao", "<index> - set ambient occlusion mode (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "OK aoMode=" + std::to_string(app.GetAmbientOcclusionModeIndex());
                }
                const auto value = ParseInt(args[0]);
                if (!value) {
                    return "ERR argument must be an integer";
                }
                app.SetAmbientOcclusionModeIndex(*value);
                return "OK aoMode=" + std::to_string(app.GetAmbientOcclusionModeIndex());
            });

        // The master switch for every runtime AO path. runtimeAoEnabled defaults to true and had no
        // switch outside the UI, so an A/B over `render.ao` alone could not reach "no runtime AO".
        // It is AND-ed with "aoMode != MaterialOnly" on all four backends (Renderer::
        // GetEffectiveAmbientOcclusionMode), so 0 here is sufficient on its own; it used to be OR-ed
        // on the three native backends, which made `render.runtimeao 0` a no-op there.
        registry.Register("render.runtimeao", "<0|1> - enable the runtime (screen-space) ambient occlusion pass (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return std::string("OK runtimeAo=") + (app.GetRuntimeAOEnabled() ? "1" : "0");
                }
                const auto value = ParseInt(args[0]);
                if (!value || (*value != 0 && *value != 1)) {
                    return "ERR usage: render.runtimeao <0|1>";
                }
                app.SetRuntimeAOEnabled(*value != 0);
                return std::string("OK runtimeAo=") + (app.GetRuntimeAOEnabled() ? "1" : "0");
            });

        // Choosing a sensible default for runtimeAoIntensity means sweeping it and diffing the
        // frames, and that has to happen inside one run: with no switch here, each value needed a
        // relaunch, and a relaunch re-randomises the temporally accumulated passes, so the
        // run-to-run noise swamped the few-LSB difference the sweep is trying to resolve.
        // The value is a linear multiplier on the occlusion ratio in SSAO_PS.hlsl
        // (visibility = saturate(1 - occlusion/weight * intensity)) and doubles as the RTAO power
        // in SWRTExecutor.cpp, so it moves both runtime AO methods.
        registry.Register("render.runtimeao.intensity", "<f> - runtime AO strength multiplier, shared by SSAO and RTAO (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "OK runtimeAoIntensity=" + FormatFloat(app.GetRuntimeAOIntensity());
                }
                const auto value = ParseFloat(args[0]);
                if (!value) {
                    return "ERR argument must be a number";
                }
                app.SetRuntimeAOIntensity(*value);
                // Negative input is clamped to 0 by RenderFeatureSettings, hence the read-back.
                return "OK runtimeAoIntensity=" + FormatFloat(app.GetRuntimeAOIntensity());
            });

        // Which generator the runtime AO slot uses. Needed alongside the intensity switch because
        // the two methods share runtimeAoIntensity: without this, whichever method the restored
        // ini happened to select decided what the sweep was actually measuring.
        // SWRT AO denoiser (SwrtAoDenoiser): temporal accumulation + edge-aware a-trous. 0 = the raw
        // per-frame AO (the old behaviour), for A/B of the camera-motion flicker it removes.
        registry.Register("render.runtimeao.denoise",
            "[0|1] [history=F] [blur=0..3] [depth=F] [normal=F] [plane=F] [showlen=0|1] - SWRT AO denoiser (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                SwrtAoDenoiseSettings s = renderer.GetSwrtAoDenoise();
                for (const std::string& arg : args) {
                    if (arg == "0" || arg == "1") {
                        s.enabled = (arg == "1");
                        continue;
                    }
                    const size_t eq = arg.find('=');
                    if (eq == std::string::npos) return "ERR unknown argument: " + arg;
                    const std::string key = arg.substr(0, eq);
                    const auto value = ParseFloat(arg.substr(eq + 1));
                    if (!value) return "ERR value of " + key + " must be a number";
                    if (key == "history") s.maxHistory = std::max(1.0f, *value);
                    else if (key == "blur") s.blurIterations = static_cast<uint32_t>(std::clamp(*value, 0.0f, 3.0f));
                    else if (key == "depth") s.depthTolerance = std::max(0.0f, *value);
                    else if (key == "normal") s.normalThreshold = std::clamp(*value, -1.0f, 1.0f);
                    else if (key == "plane") s.planeTolerance = std::max(1e-4f, *value);
                    else if (key == "showlen") s.showHistoryLength = (*value != 0.0f);
                    else return "ERR unknown key: " + key;
                }
                renderer.SetSwrtAoDenoise(s);
                return "OK denoise=" + std::string(s.enabled ? "1" : "0") + " history=" + FormatFloat(s.maxHistory) +
                       " blur=" + std::to_string(s.blurIterations) + " depth=" + FormatFloat(s.depthTolerance) +
                       " normal=" + FormatFloat(s.normalThreshold) + " plane=" + FormatFloat(s.planeTolerance);
            });

        registry.Register("render.runtimeao.method", "<0=SSAO|1=RayTraced|2=GTAO|3=CORTAO> - runtime AO generator (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "OK runtimeAoMethod=" + std::to_string(app.GetRuntimeAOMethodIndex());
                }
                const auto value = ParseInt(args[0]);
                if (!value || *value < 0 || *value > 3) {
                    return "ERR usage: render.runtimeao.method <0|1|2|3>";
                }
                app.SetRuntimeAOMethodIndex(*value);
                return "OK runtimeAoMethod=" + std::to_string(app.GetRuntimeAOMethodIndex());
            });

        // GTAO's far horizon taps read a depth mip atlas (levels 1..4, SSAO_DepthMips.sir). 0 = every tap reads
        // full-res depth (the GTAO before Hi-Z tracker H4b), for the image diff and timing of the two.
        registry.Register("render.runtimeao.gtaomips", "[0|1] - GTAO reads far taps from the depth mip atlas (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    if (args[0] != "0" && args[0] != "1") {
                        return "ERR usage: render.runtimeao.gtaomips [0|1]";
                    }
                    renderer.SetRuntimeAoGtaoDepthMips(args[0] == "1");
                }
                return std::string("OK gtaoDepthMips=") + (renderer.GetRuntimeAoGtaoDepthMips() ? "1" : "0");
            });

        // GTAO's bent normal (Hi-Z tracker H4c): the ambient diffuse looks up along it and, on DX12, a cone
        // specular occlusion uses it. 0 = AO only (the GTAO before H4c), for the image diff.
        registry.Register("render.runtimeao.bentnormal", "[0|1] - use the GTAO bent normal for ambient lighting (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                if (!args.empty()) {
                    if (args[0] != "0" && args[0] != "1") {
                        return "ERR usage: render.runtimeao.bentnormal [0|1]";
                    }
                    renderer.SetRuntimeAoGtaoBentNormal(args[0] == "1");
                }
                return std::string("OK gtaoBentNormal=") + (renderer.GetRuntimeAoGtaoBentNormal() ? "1" : "0");
            });

        registry.Register("render.path", "<0=Raster|1=HardwareRayTracing> - set render path (no argument: report current)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.empty()) {
                    return "OK renderPath=" + std::to_string(app.GetRenderPathModeIndex());
                }
                const auto value = ParseInt(args[0]);
                if (!value) {
                    return "ERR argument must be an integer";
                }
                app.SetRenderPathModeIndex(*value);
                return "OK renderPath=" + std::to_string(app.GetRenderPathModeIndex());
            });

        // Reports the GPU cost of each render-graph pass so optimisation targets can be picked
        // from measurements instead of guesses. Results lag the frame being recorded by
        // GpuTimestampProfiler::kFrameLatency frames, so the first few polls after launch are empty.
        registry.Register("render.gputime", "[detail 0|1] - per-pass GPU milliseconds for the last completed frame; detail 1 also times sub-steps inside passes (Shadow.Clear/Reset/Select/Args/Draw/Tail_c<cascade>, Shadow.Hzb/Retest_c<cascade> with render.vgocclusion shadow 1, Shadow.ClearPre), listed after the passes with per-kind sums and NOT added to total",
            [&app](const std::vector<std::string>& args) -> std::string {
                // Distinguish the two empty cases: a profiler that never initialized will stay
                // empty forever, whereas a ready one is merely still filling its latency window.
                if (!Internal::RendererAccess::Get(app).IsGpuTimingReady()) {
                    return "ERR GPU timestamp profiler failed to initialize (timing unavailable)";
                }
                if (!args.empty()) {
                    if (args[0] != "detail" || args.size() != 2) {
                        return "ERR usage: render.gputime [detail 0|1]";
                    }
                    const auto value = ParseInt(args[1]);
                    if (!value || (*value != 0 && *value != 1)) {
                        return "ERR usage: render.gputime detail 0|1";
                    }
                    Internal::RendererAccess::Get(app).SetGpuDetailTiming(*value != 0);
                    return std::string("OK detail=") + (Internal::RendererAccess::Get(app).GetGpuDetailTiming() ? "1" : "0");
                }
                const auto& timings = Internal::RendererAccess::Get(app).GetGpuPassTimings();
                if (timings.empty()) {
                    return "PENDING profiler ready but no results yet (scopesThisFrame="
                         + std::to_string(Internal::RendererAccess::Get(app).GetGpuTimingScopesThisFrame())
                         + " lastResolvedScopes="
                         + std::to_string(Internal::RendererAccess::Get(app).GetGpuTimingLastResolvedScopeCount())
                         + " frameCounter="
                         + std::to_string(Internal::RendererAccess::Get(app).GetGpuTimingFrameCounter())
                         + " askedFrame="
                         + std::to_string(Internal::RendererAccess::Get(app).GetGpuTimingLastUpdateRequestedFrame())
                         + " slotHeldFrame="
                         + std::to_string(Internal::RendererAccess::Get(app).GetGpuTimingLastUpdateSlotFrame())
                         + " slotValid="
                         + (Internal::RendererAccess::Get(app).GetGpuTimingLastUpdateSlotValid() ? "1" : "0")
                         + ")";
                }

                double total = 0.0;
                std::string out = "OK";
                for (const auto& scope : timings) {
                    total += scope.milliseconds;
                    out += ' ';
                    out += scope.name;
                    out += '=';
                    out += FormatFloat(static_cast<float>(scope.milliseconds));
                }
                out += " | total=" + FormatFloat(static_cast<float>(total));

                const auto& details = Internal::RendererAccess::Get(app).GetGpuDetailTimings();
                if (Internal::RendererAccess::Get(app).GetGpuDetailTiming() && !details.empty()) {
                    // Per-kind sums: the name up to "_c<cascade>" (e.g. "Shadow.Select").
                    std::vector<std::pair<std::string, double>> sums;
                    out += " | detail:";
                    for (const auto& scope : details) {
                        out += ' ';
                        out += scope.name;
                        out += '=';
                        out += FormatFloat(static_cast<float>(scope.milliseconds));
                        const size_t cut = scope.name.rfind("_c");
                        const std::string kind = (cut == std::string::npos) ? scope.name : scope.name.substr(0, cut);
                        auto it = std::find_if(sums.begin(), sums.end(),
                                               [&kind](const auto& entry) { return entry.first == kind; });
                        if (it == sums.end()) {
                            sums.emplace_back(kind, scope.milliseconds);
                        } else {
                            it->second += scope.milliseconds;
                        }
                    }
                    out += " | sums:";
                    for (const auto& [kind, ms] : sums) {
                        out += ' ';
                        out += kind;
                        out += '=';
                        out += FormatFloat(static_cast<float>(ms));
                    }
                }
                return out;
            });
    }
}
