#include "Application/Debug/RemoteControl/DebugSmokeMeshCommands.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Debug/SmokeSurfaceOverlay.h"
#include "Application/ApplicationCore.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Fluid/GpuIsoSurfaceExtractor.h"
#include "Renderer/Fluid/IsoSurfaceMesh.h"
#include "Renderer/Fluid/IsoSurfaceRenderMesh.h"
#include "Renderer/Fluid/ParticleSplatGrid.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Scene/SurfaceMaterialFactory.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        // The model `smoke.mesh show` added. Raw pointer, trusted only while it is still in the
        // app's static model list (the editor or a scene load may have deleted it).
        StaticModel* g_smokeMeshModel = nullptr;

        StaticModel* FindSmokeMeshModel(const ApplicationCore& app)
        {
            if (!g_smokeMeshModel) {
                return nullptr;
            }
            const std::vector<StaticModel*> models = app.GetStaticModels();
            if (std::find(models.begin(), models.end(), g_smokeMeshModel) == models.end()) {
                g_smokeMeshModel = nullptr;
            }
            return g_smokeMeshModel;
        }

        bool RemoveSmokeMeshModel(ApplicationCore& app)
        {
            StaticModel* model = FindSmokeMeshModel(app);
            if (!model) {
                return false;
            }
            app.DeleteObject(model);
            app.InvalidateRenderObjects();
            g_smokeMeshModel = nullptr;
            return true;
        }

        double MsSince(std::chrono::steady_clock::time_point start)
        {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }

        // Meshes the current smoke density on the CPU and on the GPU and compares them. Both run inside one
        // command, so the frame cannot advance the sim between them. ExtractNow leaves the extractor's buffers
        // in draw state; with smoke.mesh live ... gpu on, the next frame overwrites them anyway.
        std::string GpuCheck(ApplicationCore& app, float iso)
        {
            RenderEngine& renderer = Internal::RendererAccess::Get(app);
            std::string error;
            Renderer::Fluid::GpuIsoSurfaceExtractor* extractor = renderer.GetSmokeSurfaceExtractor(&error);
            if (!extractor) {
                return "ERR GPU iso-surface extractor unavailable: " + error;
            }
            SmokeVolumeSim& sim = renderer.GetSmokeSimMutable();
            const auto start = std::chrono::steady_clock::now();

            std::vector<float> density;
            if (!sim.ReadbackDensity(density)) {
                return "ERR smoke density readback failed (smoke sim not running / not allocated?)";
            }
            Renderer::Fluid::SplatGridDesc desc;
            desc.origin[0] = sim.GetOriginX();
            desc.origin[1] = sim.GetOriginY();
            desc.origin[2] = sim.GetOriginZ();
            desc.cellSize = sim.GetCellSize();
            desc.dims[0] = sim.GetCountX();
            desc.dims[1] = sim.GetCountY();
            desc.dims[2] = sim.GetCountZ();
            Renderer::Fluid::IsoSurfaceMesh mesh;
            Renderer::Fluid::ExtractIsoSurface(desc, density.data(), iso, 0.0f, mesh);
            const uint32_t cpuTris = mesh.TriangleCount();
            const double cpuVolume = Renderer::Fluid::IsoSurfaceVolume(mesh);

            Renderer::Fluid::GpuIsoSurfaceInputs inputs;
            inputs.densityState = sim.GetCurrentStateGpuVA();
            for (int c = 0; c < 3; ++c) {
                inputs.dims[c] = desc.dims[c];
                inputs.origin[c] = desc.origin[c];
            }
            inputs.cellSize = desc.cellSize;
            inputs.iso = iso;
            const float savedIso = extractor->GetIso();
            extractor->SetIso(iso);
            const bool extracted = extractor->ExtractNow(inputs, error);
            extractor->SetIso(savedIso);
            if (!extracted) {
                return "ERR GPU extract failed: " + error;
            }
            uint32_t gpuTris = 0;
            uint32_t requested = 0;
            if (!extractor->ReadCounts(gpuTris, requested, error)) {
                return "ERR GPU counter readback failed: " + error;
            }
            std::vector<Renderer::Vertex> vertices;
            if (gpuTris > 0 && !extractor->ReadVertices(gpuTris, vertices, error)) {
                return "ERR GPU vertex readback failed: " + error;
            }
            double gpuVolume = 0.0;
            for (size_t t = 0; t + 2 < vertices.size(); t += 3) {
                const float* a = vertices[t].position;
                const float* b = vertices[t + 1].position;
                const float* c = vertices[t + 2].position;
                const double cx = double(b[1]) * double(c[2]) - double(b[2]) * double(c[1]);
                const double cy = double(b[2]) * double(c[0]) - double(b[0]) * double(c[2]);
                const double cz = double(b[0]) * double(c[1]) - double(b[1]) * double(c[0]);
                gpuVolume += (double(a[0]) * cx + double(a[1]) * cy + double(a[2]) * cz) / 6.0;
            }

            const double scale = (std::max)(std::abs(cpuVolume), 1e-9);
            const double relDiff = std::abs(gpuVolume - cpuVolume) / scale;
            const bool ok = cpuTris == gpuTris && requested == gpuTris && relDiff <= 1e-3;
            std::ostringstream out;
            out << std::fixed << std::setprecision(6);
            out << (ok ? "OK" : "FAIL") << " cpuTris=" << cpuTris << " gpuTris=" << gpuTris
                << " requested=" << requested << " cpuV=" << cpuVolume << " gpuV=" << gpuVolume
                << " relDiff=" << relDiff << std::setprecision(3) << " ms=" << MsSince(start);
            return out.str();
        }
    }

    void RegisterSmokeMeshCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("smoke.mesh", "[iso] [show [r g b]] | hide | live on [iso] [gpu] | live off | live status | gpucheck [iso] - read the GPU smoke density back (waits for the GPU) and mesh its iso level (default 0.5) with marching tetrahedra; reports density range, triangles, open edges, volume and timings; show = also add the mesh to the scene as an opaque static model (a snapshot, replacing the previous one), hide = remove it. live = re-mesh every frame from a non-blocking readback ring (~3 frames late) into a fixed-capacity scene mesh (bounds = the smoke box at 'on'); with 'gpu' the surface is meshed by a compute shader straight from the sim state (one frame behind, no readback, drawn indirectly). gpucheck = mesh the same density on the CPU and the GPU once (blocking) and compare triangle counts and volume. DX12-only like the smoke sim",
            [&app](const std::vector<std::string>& args) -> std::string {
                constexpr const char* USAGE = "ERR usage: smoke.mesh [iso > 0] [show [r g b]] | hide | live on [iso] [gpu] | live off | live status | gpucheck [iso]";
                if (!args.empty() && args[0] == "live") {
                    SmokeSurfaceOverlay& live = Tools::GetDebugOverlays(app).GetSmokeSurfaceOverlay();
                    if (args.size() == 2 && args[1] == "off") {
                        live.Disable(app);
                        return "OK live=0";
                    }
                    if (args.size() == 2 && args[1] == "status") {
                        return live.Status();
                    }
                    if (args.size() >= 2 && args.size() <= 4 && args[1] == "on") {
                        float liveIso = 0.5f;
                        bool gpu = false;
                        bool haveIso = false;
                        for (size_t a = 2; a < args.size(); ++a) {
                            if (args[a] == "gpu" && !gpu) {
                                gpu = true;
                                continue;
                            }
                            const auto value = ParseFloat(args[a]);
                            if (haveIso || !value || !(*value > 0.0f)) {
                                return USAGE;
                            }
                            liveIso = *value;
                            haveIso = true;
                        }
                        return live.Enable(app, liveIso, gpu);
                    }
                    return USAGE;
                }
                if (!args.empty() && args[0] == "gpucheck") {
                    float checkIso = 0.5f;
                    if (args.size() > 2) {
                        return USAGE;
                    }
                    if (args.size() == 2) {
                        const auto value = ParseFloat(args[1]);
                        if (!value || !(*value > 0.0f)) {
                            return USAGE;
                        }
                        checkIso = *value;
                    }
                    return GpuCheck(app, checkIso);
                }
                if (args.size() == 1 && args[0] == "hide") {
                    return RemoveSmokeMeshModel(app) ? "OK hidden" : "OK nothing shown";
                }
                size_t i = 0;
                float iso = 0.5f;
                if (i < args.size() && args[i] != "show") {
                    const auto value = ParseFloat(args[i]);
                    if (!value || !(*value > 0.0f)) {
                        return USAGE;
                    }
                    iso = *value;
                    ++i;
                }
                bool show = false;
                // Pale grey by eye, so the plume reads apart from the scene.
                float tint[3] = { 0.78f, 0.78f, 0.80f };
                if (i < args.size() && args[i] == "show") {
                    show = true;
                    ++i;
                    if (i + 3 == args.size()) {
                        for (int c = 0; c < 3; ++c) {
                            const auto value = ParseFloat(args[i + size_t(c)]);
                            if (!value || *value < 0.0f || *value > 1.0f) {
                                return USAGE;
                            }
                            tint[c] = *value;
                        }
                        i += 3;
                    }
                }
                if (i != args.size()) {
                    return USAGE;
                }

                RenderEngine& renderer = Internal::RendererAccess::Get(app);
                SmokeVolumeSim& sim = renderer.GetSmokeSimMutable();
                const auto readStart = std::chrono::steady_clock::now();
                std::vector<float> density;
                if (!sim.ReadbackDensity(density)) {
                    return "ERR smoke density readback failed (smoke sim not running / not allocated?)";
                }
                const double readMs = MsSince(readStart);

                Renderer::Fluid::SplatGridDesc desc;
                desc.origin[0] = sim.GetOriginX();
                desc.origin[1] = sim.GetOriginY();
                desc.origin[2] = sim.GetOriginZ();
                desc.cellSize = sim.GetCellSize();
                desc.dims[0] = sim.GetCountX();
                desc.dims[1] = sim.GetCountY();
                desc.dims[2] = sim.GetCountZ();

                float minDensity = density.empty() ? 0.0f : density[0];
                float maxDensity = minDensity;
                uint32_t above = 0;
                for (const float d : density) {
                    minDensity = (std::min)(minDensity, d);
                    maxDensity = (std::max)(maxDensity, d);
                    above += d > iso ? 1u : 0u;
                }

                const auto meshStart = std::chrono::steady_clock::now();
                Renderer::Fluid::IsoSurfaceMesh mesh;
                // Outside the box counts as empty air, so a plume touching a wall is capped.
                Renderer::Fluid::ExtractIsoSurface(desc, density.data(), iso, 0.0f, mesh);
                const double meshMs = MsSince(meshStart);

                std::ostringstream out;
                out << std::fixed << std::setprecision(3);
                out << "OK dims=" << desc.dims[0] << "x" << desc.dims[1] << "x" << desc.dims[2]
                    << " cell=" << desc.cellSize
                    << " iso=" << iso
                    << " density=" << minDensity << ".." << maxDensity
                    << " cellsAbove=" << above
                    << " tris=" << mesh.TriangleCount()
                    << " openEdges=" << Renderer::Fluid::CountOpenEdges(mesh)
                    << " volume=" << Renderer::Fluid::IsoSurfaceVolume(mesh)
                    << " readMs=" << readMs << " meshMs=" << meshMs;
                if (show) {
                    if (mesh.TriangleCount() == 0) {
                        return out.str() + " ERR empty mesh, nothing to show";
                    }
                    const auto convertStart = std::chrono::steady_clock::now();
                    const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
                    Renderer::Mesh renderMesh = Renderer::Fluid::BuildIsoSurfaceRenderMesh(mesh, white);
                    RemoveSmokeMeshModel(app);
                    StaticModel* model = app.CreateStaticModel();
                    if (!model) {
                        return "ERR could not create a static model";
                    }
                    model->AddStaticMesh(std::move(renderMesh),
                                         Renderer::MakeOpaqueSurfaceMaterial(tint[0], tint[1], tint[2], 0.9f, 0.0f));
                    app.InvalidateRenderObjects();
                    g_smokeMeshModel = model;
                    out << " shown=1 convertMs=" << MsSince(convertStart);
                }
                return out.str();
            });
    }
}
