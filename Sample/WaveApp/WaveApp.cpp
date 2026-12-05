#include "WaveApp.h"
#include "Application/Tools/AppTools.h"

#include "ApplicationCore.h"
#include "Application/RenderTypes/Materials.h"
#include "Light/DefaultSunLight.h"
#include "ApplicationEntryPoint.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Input/CameraInputBinding.h"
#include "Input/InputSystem.h"
#include "Object/StaticModel.h"
#include "UI/ImGuiCoordinator.h"
#include "UI/UIText.h"
import Sasami.Common;
#include "imgui.h"
#include <windows.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>
#include <boost/signals2/connection.hpp>
#include "Application/UI/UIParts.h"
#include "Application/UI/UILayout.h"
#include "Application/RenderTypes/Ocean.h"

namespace SasamiEngine::Sample::Wave
{
    using namespace Application::Ocean;
    namespace
    {
        // Sea bed: 4.5 m deep around the origin, rising 1 in 4 toward +x; the waterline (bed = 0)
        // sits near x = 18 and wiggles with z so the surf line is not a straight edge.
        float SeaBedHeight(float x, float z)
        {
            const float slope = -4.5f + 0.25f * x + 0.5f * std::sin(0.17f * z) + 0.25f * std::sin(0.41f * z + 1.3f);
            return (std::max)(slope, -6.0f);
        }

        double NowMs()
        {
            using Clock = std::chrono::steady_clock;
            return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        }

        constexpr float kOceanSize = 60.0f;
        std::string FormatSelfTest(uint32_t passed, uint32_t total, const std::vector<std::string>& failures)
        {
            std::string out = (passed == total ? "OK" : "FAIL");
            out += " checks=" + std::to_string(passed) + "/" + std::to_string(total);
            for (const std::string& failure : failures) {
                out += " [" + failure + "]";
            }
            return out;
        }
    }

    void WaveApp::OnInit(ApplicationCore& app)
    {
        m_camera = app.CreateCameraObject();
        if (!m_camera) {
            DebugLog("WaveApp: Camera object creation failed.\n");
            app.RequestQuit();
            return;
        }
        if (!app.SetMainCamera(m_camera)) {
            DebugLog("WaveApp: SetMainCamera failed.\n");
            app.RequestQuit();
            return;
        }
        // Standing out at sea, looking toward the beach (+x) and slightly down.
        m_camera->SetTarget(-12.0f, 4.0f, -10.0f);
        m_camera->SetYawPitch(1.0f, 0.25f);
        m_camera->SetMoveSpeed(5.0f);
        m_camera->SetClipPlanes(0.0005f, 500.0f);

        app.UseDefaultRenderNodePreset();

        app.SetDirectionalLight(MakeDefaultSunLight());

        RebuildWindWaves();
        // The cluster DAG is built from the submitted vertices and would not see the in-place writes.
        app.SetUseMeshShader(false);

        m_beachModel = app.CreateStaticModel();
        m_waterModel = app.CreateStaticModel();
        m_foliageModel = app.CreateStaticModel();
        m_rockModel = app.CreateStaticModel();
        m_diffuseModel = app.CreateStaticModel();
        if (!m_beachModel || !m_waterModel || !m_foliageModel || !m_rockModel || !m_diffuseModel) {
            DebugLog("WaveApp: model creation failed.\n");
            app.RequestQuit();
            return;
        }
        BuildBeach();
        m_wind.ConfigureFoliage(&SeaBedHeight, m_time);
        // Two-sided blades are separate triangles (WindFoliage), so the default back-face cull is fine.
        m_foliageModel->AddStaticMesh(m_wind.FoliageMesh(), MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.8f, 0.0f));
        // Water, grass and diffuse particles are rewritten in place (UpdateStaticMeshVertices), so their vertex
        // buffers must stay CpuToGpu.
        m_foliageModel->SetDynamicVertices(0, true);
        m_ocean.Configure(OceanSurfaceSettings{}, &SeaBedHeight);
        m_ocean.Update(m_waves, m_time, 0.0f, &m_wind.Field());
        m_flip.Init(&SeaBedHeight);
        BuildRocks();
        {
            // Rough and faintly emissive: WaveApp has no ambient light, so foam in shadow would be black.
            SurfaceMaterial foam = MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.9f, 0.0f);
            for (int c = 0; c < 3; ++c) {
                foam.emissive[c] = 0.5f;
            }
            m_diffuseModel->AddStaticMesh(m_flip.DiffuseMesh(), foam);
            m_diffuseModel->SetDynamicVertices(0, true);
        }
        PushWaterMesh(app);

        m_inputConnections = ConnectCameraInput([this]() { return m_camera; });

        RegisterCommands(app);
        ImGuiCoordinator::Instance().RegisterTab("Wave", "Wave", "Waves", [this, &app]() { DrawWaveTab(app); });
    }

    void WaveApp::BuildBeach()
    {
        const uint32_t n = 96;
        const uint32_t side = n + 1;
        const float step = kOceanSize / static_cast<float>(n);
        const float origin = -0.5f * kOceanSize;
        const float h = 0.05f;

        Mesh mesh;
        mesh.vertices.assign(side * side, Vertex{});
        mesh.indices.clear();
        for (uint32_t zi = 0; zi < side; ++zi) {
            for (uint32_t xi = 0; xi < side; ++xi) {
                const float x = origin + step * xi;
                const float z = origin + step * zi;
                Vertex& v = mesh.vertices[zi * side + xi];
                v.position[0] = x;
                v.position[1] = SeaBedHeight(x, z);
                v.position[2] = z;
                const float dx = (SeaBedHeight(x + h, z) - SeaBedHeight(x - h, z)) / (2.0f * h);
                const float dz = (SeaBedHeight(x, z + h) - SeaBedHeight(x, z - h)) / (2.0f * h);
                const float len = std::sqrt(dx * dx + 1.0f + dz * dz);
                v.normal[0] = -dx / len;
                v.normal[1] = 1.0f / len;
                v.normal[2] = -dz / len;
                // Wet sand below the waterline is darker.
                const float wet = v.position[1] < 0.1f ? 0.7f : 1.0f;
                v.color[0] = wet;
                v.color[1] = wet;
                v.color[2] = wet;
                v.color[3] = 1.0f;
                v.uv[0] = static_cast<float>(xi) / n;
                v.uv[1] = static_cast<float>(zi) / n;
            }
        }
        for (uint32_t z = 0; z < n; ++z) {
            for (uint32_t x = 0; x < n; ++x) {
                const uint32_t i0 = z * side + x;
                const uint32_t i1 = i0 + 1;
                const uint32_t i2 = i0 + side;
                const uint32_t i3 = i2 + 1;
                mesh.indices.insert(mesh.indices.end(), { i0, i2, i1, i1, i2, i3 });
            }
        }
        m_beachModel->ClearModel();
        m_beachModel->AddStaticMesh(std::move(mesh), MakeOpaqueSurfaceMaterial(0.76f, 0.68f, 0.50f, 0.95f, 0.0f));
    }

    // The solver's rock shape: the upper half of the ellipsoid, then a vertical wall from its equator down to
    // cy - ry (inside the bed). Separate wall vertices keep the normals horizontal there.
    void WaveApp::BuildRocks()
    {
        m_rockModel->ClearModel();
        if (m_flip.Rocks().empty()) {
            return;
        }
        const uint32_t rings = 8;
        const uint32_t segments = 24;
        const float pi = 3.14159265f;
        Mesh mesh;
        auto addVertex = [&mesh](float x, float y, float z, float nx, float ny, float nz) {
            Vertex v{};
            const float len = std::sqrt(nx * nx + ny * ny + nz * nz);
            v.position[0] = x;
            v.position[1] = y;
            v.position[2] = z;
            v.normal[0] = nx / len;
            v.normal[1] = ny / len;
            v.normal[2] = nz / len;
            for (int c = 0; c < 4; ++c) {
                v.color[c] = 1.0f;
            }
            mesh.vertices.push_back(v);
            return static_cast<uint32_t>(mesh.vertices.size() - 1);
        };
        // Wind each triangle so its face normal agrees with the vertex normals (outward).
        auto addTriangle = [&mesh](uint32_t a, uint32_t b, uint32_t c) {
            const float* pa = mesh.vertices[a].position;
            const float* pb = mesh.vertices[b].position;
            const float* pc = mesh.vertices[c].position;
            const float e1[3] = { pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2] };
            const float e2[3] = { pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2] };
            const float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
            float vn[3] = { 0.0f, 0.0f, 0.0f };
            for (uint32_t i : { a, b, c }) {
                for (int k = 0; k < 3; ++k) {
                    vn[k] += mesh.vertices[i].normal[k];
                }
            }
            if (n[0] * vn[0] + n[1] * vn[1] + n[2] * vn[2] < 0.0f) {
                mesh.indices.insert(mesh.indices.end(), { a, b, c });
            } else {
                mesh.indices.insert(mesh.indices.end(), { a, c, b });
            }
        };
        for (const FlipRock& rock : m_flip.Rocks()) {
            const float* c = rock.center;
            const float* r = rock.radius;
            // Dome: ring 0 is the equator, ring `rings` the top (one vertex per segment, degenerate but simple).
            const uint32_t dome = static_cast<uint32_t>(mesh.vertices.size());
            for (uint32_t i = 0; i <= rings; ++i) {
                const float lat = 0.5f * pi * static_cast<float>(i) / rings;
                for (uint32_t j = 0; j < segments; ++j) {
                    const float lon = 2.0f * pi * static_cast<float>(j) / segments;
                    const float ux = std::cos(lat) * std::cos(lon);
                    const float uy = std::sin(lat);
                    const float uz = std::cos(lat) * std::sin(lon);
                    addVertex(c[0] + r[0] * ux, c[1] + r[1] * uy, c[2] + r[2] * uz, ux / r[0], uy / r[1], uz / r[2]);
                }
            }
            for (uint32_t i = 0; i < rings; ++i) {
                for (uint32_t j = 0; j < segments; ++j) {
                    const uint32_t j1 = (j + 1) % segments;
                    const uint32_t i0 = dome + i * segments + j;
                    const uint32_t i1 = dome + i * segments + j1;
                    const uint32_t i2 = dome + (i + 1) * segments + j;
                    const uint32_t i3 = dome + (i + 1) * segments + j1;
                    addTriangle(i0, i1, i2);
                    if (i + 1 < rings) {
                        addTriangle(i1, i3, i2);
                    }
                }
            }
            const uint32_t wall = static_cast<uint32_t>(mesh.vertices.size());
            for (uint32_t j = 0; j < segments; ++j) {
                const float lon = 2.0f * pi * static_cast<float>(j) / segments;
                const float ux = std::cos(lon);
                const float uz = std::sin(lon);
                addVertex(c[0] + r[0] * ux, c[1], c[2] + r[2] * uz, ux / r[0], 0.0f, uz / r[2]);
                addVertex(c[0] + r[0] * ux, c[1] - r[1], c[2] + r[2] * uz, ux / r[0], 0.0f, uz / r[2]);
            }
            for (uint32_t j = 0; j < segments; ++j) {
                const uint32_t j1 = (j + 1) % segments;
                const uint32_t t0 = wall + 2 * j;
                const uint32_t t1 = wall + 2 * j1;
                addTriangle(t0, t0 + 1, t1);
                addTriangle(t1, t0 + 1, t1 + 1);
            }
        }
        m_rockModel->AddStaticMesh(std::move(mesh), MakeOpaqueSurfaceMaterial(0.32f, 0.30f, 0.28f, 0.9f, 0.0f));
    }

    void WaveApp::PushWaterMesh(ApplicationCore& app)
    {
        const double start = NowMs();
        m_waterModel->ClearModel();
        // Low roughness so the sun glints off the crests; foam whitens the vertex colour.
        SurfaceMaterial water = MakeOpaqueSurfaceMaterial(1.0f, 1.0f, 1.0f, 0.12f, 0.0f);
        // A faint teal glow stands in for light scattered inside the water. WaveApp has no ambient term, so the
        // FLIP tank's side walls, which lie in the shadow of the tank's own surface, rendered pure black.
        for (int c = 0; c < 3; ++c) {
            water.emissive[c] = WaveFlipTank::kWaterColor[c] * 0.6f;
        }
        m_waterModel->AddStaticMesh(CurrentWaterMesh(), water);
        m_waterModel->SetDynamicVertices(0, true);
        // Full rebuild (ClearRenderObjects waits for the GPU); only for init and topology changes.
        app.InvalidateRenderObjects();
        m_waterMeshIndex = SIZE_MAX;
        m_foliageMeshIndex = SIZE_MAX;
        m_diffuseMeshIndex = SIZE_MAX;
        ++m_fullPushes;
        m_pushMs = static_cast<float>(NowMs() - start);
    }

    bool WaveApp::WriteWaterVertices(ApplicationCore& app)
    {
        return WriteMeshVertices(app, CurrentWaterMesh(), m_waterMeshIndex, &m_pushMs);
    }

    bool WaveApp::WriteMeshVertices(ApplicationCore& app, const Mesh& mesh, size_t& meshIndex, float* outMs)
    {
        if (meshIndex == SIZE_MAX) {
            meshIndex = app.FindSubmittedMesh(mesh);
            if (meshIndex == SIZE_MAX) {
                return false;
            }
        }
        const double start = NowMs();
        const bool ok = app.UpdateSubmittedMeshVertices(meshIndex, mesh);
        *outMs = static_cast<float>(NowMs() - start);
        if (!ok) {
            meshIndex = SIZE_MAX;
        }
        return ok;
    }

    void WaveApp::UpdateFoliage(ApplicationCore& app)
    {
        if (!m_wind.UpdateFoliage(m_time)) {
            return;
        }
        // Same rule as the water: an unknown index waits for the next submit, a failed known write rebuilds.
        const bool known = m_foliageMeshIndex != SIZE_MAX;
        if (!WriteMeshVertices(app, m_wind.FoliageMesh(), m_foliageMeshIndex, &m_foliagePushMs) && known) {
            PushWaterMesh(app);
        }
    }

    void WaveApp::UpdateDiffuseMesh(ApplicationCore& app)
    {
        // FLIP mode only. Leaving it rebuilds every model, which re-uploads the empty mesh added in OnInit.
        m_flip.UpdateDiffuseMesh();
        const bool known = m_diffuseMeshIndex != SIZE_MAX;
        if (!WriteMeshVertices(app, m_flip.DiffuseMesh(), m_diffuseMeshIndex, &m_diffusePushMs) && known) {
            PushWaterMesh(app);
        }
    }

    void WaveApp::RebuildWindWaves()
    {
        m_wind.BuildWaves(m_waves);
        m_baseWaves = m_waves.Waves();
        std::vector<GerstnerWave>& waves = m_waves.MutableWaves();
        for (size_t i = 0; i < waves.size(); ++i) {
            waves[i].amplitude = m_baseWaves[i].amplitude * m_amplitudeScale;
            waves[i].steepness = m_baseWaves[i].steepness * m_steepnessScale;
        }
    }

    void WaveApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        if (m_camera) {
            m_camera->Update(deltaTime);
        }
        if (!m_waterModel) {
            return;
        }
        if (m_wind.IsDirty()) {
            RebuildWindWaves();
        }
        if (m_flipMode) {
            if (!m_paused) {
                m_time += deltaTime;   // the wind keeps blowing over the grass while the tank runs
            }
            UpdateFoliage(app);
            m_flip.ResetIfPending();
            if (!m_paused) {
                m_flip.Step(m_waves, m_time, deltaTime);
            }
            UpdateDiffuseMesh(app);
            const bool known = m_waterMeshIndex != SIZE_MAX;
            if (!WriteWaterVertices(app) && known) {
                PushWaterMesh(app);
            }
            return;
        }
        if (m_resolutionDirty) {
            m_ocean.Configure(m_ocean.Settings(), &SeaBedHeight);
            m_resolutionDirty = false;
            m_ocean.Update(m_waves, m_time, 0.0f, &m_wind.Field());
            PushWaterMesh(app);
            return;
        }
        const float dt = m_paused ? 0.0f : deltaTime;
        m_time += dt;
        const double start = NowMs();
        m_ocean.Update(m_waves, m_time, dt, &m_wind.Field());
        m_updateMs = static_cast<float>(NowMs() - start);
        UpdateRockFoam(dt);
        UpdateFoliage(app);
        // Before the first submit after a rebuild the mesh is not in the submitter yet; skip the write
        // rather than rebuilding again. A write that fails on a known index falls back to a rebuild.
        const bool known = m_waterMeshIndex != SIZE_MAX;
        if (!WriteWaterVertices(app) && known) {
            PushWaterMesh(app);
        }
    }

    void WaveApp::OnRender(ApplicationCore& app)
    {
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void WaveApp::OnShutdown(ApplicationCore& app)
    {
        m_inputConnections.clear();
        app.ClearObjects();
        m_camera = nullptr;
        m_beachModel = nullptr;
        m_rockModel = nullptr;
        m_waterModel = nullptr;
        m_foliageModel = nullptr;
        m_diffuseModel = nullptr;
    }

    const Mesh& WaveApp::CurrentWaterMesh() const
    {
        return m_flipMode ? m_flip.SurfaceMesh() : m_ocean.GetMesh();
    }

    void WaveApp::SetFlipMode(ApplicationCore& app, bool on)
    {
        if (on == m_flipMode) {
            return;
        }
        m_flipMode = on;
        if (on) {
            m_flip.Reset();
        }
        // Topology changes between the ocean grid and the tank height field.
        PushWaterMesh(app);
    }

    std::string WaveApp::FlipStatusLine() const
    {
        return m_flip.StatusLine(m_flipMode, m_pushMs, m_waterMeshIndex, m_fullPushes);
    }

    std::string WaveApp::DiffuseCommand(const std::vector<std::string>& args)
    {
        if (!args.empty() && args[0] == "selftest") {
            std::vector<std::string> failures;
            uint32_t total = 0;
            const uint32_t passed = RunFlipDiffuseSelfTest(&failures, &total);
            return FormatSelfTest(passed, total, failures);
        }
        return m_flip.DiffuseCommand(args, m_diffusePushMs, m_diffuseMeshIndex);
    }

    std::string WaveApp::FlipCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        const std::string sub = args.empty() ? "status" : args[0];
        if (sub == "selftest") {
            std::vector<std::string> failures;
            uint32_t total = 0;
            const uint32_t passed = RunFlipWaterSelfTest(&failures, &total);
            return FormatSelfTest(passed, total, failures);
        }
        if (sub == "on" || sub == "off") {
            SetFlipMode(app, sub == "on");
            return FlipStatusLine();
        }
        if (sub == "status") {
            return FlipStatusLine();
        }
        // The rest change settings; key=value pairs (or "tall 0|1") apply on the next reset.
        bool reset = sub == "reset";
        bool rocksChanged = false;
        const std::string error = m_flip.ApplySettings(args, reset ? 1 : 0, reset, rocksChanged);
        if (rocksChanged) {
            m_rockFoam.Reset();   // foam of removed rocks would otherwise linger (and stay while paused)
            BuildRocks();
            PushWaterMesh(app);
        }
        if (!error.empty()) {
            return error;
        }
        if (!reset) {
            return "ERR usage: wave.flip selftest | on | off | status | reset [key=value] | tall 0|1 | quad 0|1 | leaf L | vel V | curv C | band N | "
                   "aol 0|1 | aola A | aolref V | aolmin N | aolmax N | smooth N | paddle A | period T | ocean 0|1 | gain G | ppa N | flip R | parallel 0|1 | rock 0|1";
        }
        if (m_flipMode) {
            m_flip.Reset();
        }
        return FlipStatusLine();
    }

    void WaveApp::UpdateRockFoam(float dt)
    {
        if (!m_rockFoam.Settings().enabled) {
            // Off: Update already wrote the ocean's own colours; start clean when it comes back on.
            m_rockFoam.Reset();
            return;
        }
        const OceanSurfaceSettings& s = m_ocean.Settings();
        m_rockFoam.Update(m_ocean.GetMesh(), m_ocean.Jacobian(), s.resolution + 1, s.size / static_cast<float>(s.resolution),
            m_flip.Rocks(), dt);
        m_ocean.ApplyExtraFoam(m_rockFoam.Foam());
    }

    std::string WaveApp::RockFoamCommand(const std::vector<std::string>& args)
    {
        const std::string sub = args.empty() ? "status" : args[0];
        if (sub == "selftest") {
            std::vector<std::string> failures;
            uint32_t total = 0;
            const uint32_t passed = RunRockFoamSelfTest(&failures, &total);
            return FormatSelfTest(passed, total, failures);
        }
        if (sub == "on" || sub == "off") {
            m_rockFoam.MutableSettings().enabled = sub == "on";
        } else if (sub == "reset") {
            m_rockFoam.Reset();
        } else if (sub != "status") {
            const std::string error = m_rockFoam.ApplySettings(args);
            if (!error.empty()) {
                return error;
            }
        }
        return m_rockFoam.StatusLine();
    }

    std::string WaveApp::StatusLine() const
    {
        const OceanSurfaceStats& stats = m_ocean.Stats();
        const OceanSurfaceSettings& s = m_ocean.Settings();
        char buf[512];
        std::snprintf(buf, sizeof(buf),
            "OK t=%.2f paused=%d res=%u verts=%u amp=%.2f steep=%.2f minJ=%.3f maxH=%.2f foamVerts=%u "
            "foamj=%.2f decay=%.2f shore=%.2f updateMs=%.2f pushMs=%.2f meshIndex=%d fullPushes=%u fps=%.1f",
            m_time, m_paused ? 1 : 0, s.resolution, stats.vertices, m_amplitudeScale, m_steepnessScale,
            stats.minJacobian, stats.maxHeight, stats.foamVertices, s.foamJacobian, s.foamDecay, s.shoreFoamDepth,
            m_updateMs, m_pushMs, m_waterMeshIndex == SIZE_MAX ? -1 : static_cast<int>(m_waterMeshIndex), m_fullPushes,
            ImGui::GetIO().Framerate);
        return buf;
    }

    std::string WaveApp::ApplySetting(const std::string& key, const std::string& value)
    {
        const std::optional<float> parsed = Debug::ParseFiniteFloat(value);
        if (!parsed) {
            return "bad " + key;
        }
        const float f = *parsed;
        OceanSurfaceSettings& s = m_ocean.MutableSettings();
        if (key == "amp" || key == "steep") {
            (key == "amp" ? m_amplitudeScale : m_steepnessScale) = (std::max)(f, 0.0f);
            std::vector<GerstnerWave>& waves = m_waves.MutableWaves();
            for (size_t i = 0; i < waves.size() && i < m_baseWaves.size(); ++i) {
                waves[i].amplitude = m_baseWaves[i].amplitude * m_amplitudeScale;
                waves[i].steepness = m_baseWaves[i].steepness * m_steepnessScale;
            }
        } else if (key == "foamj") {
            s.foamJacobian = f;
        } else if (key == "decay") {
            s.foamDecay = (std::max)(f, 0.01f);
        } else if (key == "shore") {
            s.shoreFoamDepth = (std::max)(f, 0.0f);
        } else if (key == "shoal") {
            s.shoalDepth = (std::max)(f, 0.01f);
        } else if (key == "res") {
            if (!Debug::ToCount(f, 8u, 512u, s.resolution)) {
                return "bad " + key;
            }
            m_resolutionDirty = true;
        } else if (key == "pause") {
            m_paused = f != 0.0f;
        } else if (key == "time") {
            m_time = f;
        } else {
            return "unknown key " + key;
        }
        return "";
    }

    void WaveApp::RegisterCommands(ApplicationCore& app)
    {
        Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
        if (!registry) {
            return;
        }
        // The lambdas capture this; WaveApp outlives the registry (ApplicationEntryPoint.h declares
        // the application before ApplicationCore).
        registry->Register("wave.status", "- Gerstner ocean state, foam counts and CPU timings",
            [this](const std::vector<std::string>&) -> std::string { return StatusLine(); });
        registry->Register("wave.set",
            "key=value ... - amp= steep= (scales of the default waves) foamj= decay= shore= shoal= res= pause=0|1 time=",
            [this](const std::vector<std::string>& args) -> std::string {
                for (const std::string& arg : args) {
                    const size_t eq = arg.find('=');
                    if (eq == std::string::npos) {
                        return "ERR expected key=value, got " + arg;
                    }
                    const std::string error = ApplySetting(arg.substr(0, eq), arg.substr(eq + 1));
                    if (!error.empty()) {
                        return "ERR " + error;
                    }
                }
                return StatusLine();
            });
        registry->Register("wave.selftest", "- analytic Gerstner checks (crest height, period, normals, Jacobian fold)",
            [](const std::vector<std::string>&) -> std::string {
                std::vector<std::string> failures;
                uint32_t total = 0;
                const uint32_t passed = RunGerstnerSelfTest(&failures, &total);
                return FormatSelfTest(passed, total, failures);
            });
        registry->Register("wave.wind",
            "status | selftest | [speed= dir= gust= gustlen= gustwidth= veer= fetch= waves=0|1 swell= ripples= ripplelen= rippleamp= "
            "foliage=0|1 stiff= maxbend= flutter=] - one coastal wind (Taylor 1938 frozen gusts) driving the JONSWAP swell "
            "(Hasselmann 1973 / Horvath 2015), gust ripples and Sousa 2007 grass bending",
            [this](const std::vector<std::string>& args) -> std::string { return WindCommand(args); });
        registry->Register("wave.flip",
            "selftest | on | off | status | reset [tall= quad= leaf= vel= curv= band= aol= aola= aolref= aolmin= aolmax= smooth= paddle= period= ppa= flip= parallel=] | tall 0|1 ... "
            "- FLIP water tank (Zhu & Bridson 2005), tall-cell pressure (Irving et al. 2006), "
            "quadtree columns (Narita et al. 2025, piecewise-constant leaves), "
            "adaptive optical layers (Narita & Kanai PG2026, aol=1)",
            [this, &app](const std::vector<std::string>& args) -> std::string { return FlipCommand(app, args); });
        registry->Register("wave.diffuse",
            "status | selftest | reset | [on= dta= dtamax= dwc= dwcmax= dek= dekmax= kta= kwc= max= life= lifemax= buoy= drag=] "
            "- spray/foam/bubble particles on the FLIP tank (Ihmsen, Akinci, Akinci & Teschner 2012); not drawn yet",
            [this](const std::vector<std::string>& args) -> std::string { return DiffuseCommand(args); });
        registry->Register("wave.rockfoam",
            "status | on | off | reset | selftest | [on= range= height= inject= diffuse= decay=] - foam buffer around the "
            "rocks on the Gerstner sea (Sea of Thieves 2018 style: inject, blur, fade on the vertex grid)",
            [this](const std::vector<std::string>& args) -> std::string { return RockFoamCommand(args); });
    }

    std::string WaveApp::WindStatusLine() const
    {
        return m_wind.StatusLine(m_ocean.Stats().meanGust, m_foliagePushMs, m_foliageMeshIndex, m_time);
    }

    std::string WaveApp::WindCommand(const std::vector<std::string>& args)
    {
        if (!args.empty() && args[0] == "selftest") {
            std::vector<std::string> failures;
            uint32_t total = 0;
            uint32_t passed = 0;
            uint32_t part = 0;
            passed += RunCoastalWindSelfTest(&failures, &part);
            total += part;
            passed += RunWindWaveSpectrumSelfTest(&failures, &part);
            total += part;
            passed += RunWindFoliageSelfTest(&failures, &part);
            total += part;
            return FormatSelfTest(passed, total, failures);
        }
        const std::string error = m_wind.ApplySettings(args);
        if (!error.empty()) {
            return error;
        }
        if (m_wind.IsDirty()) {
            RebuildWindWaves();
        }
        return WindStatusLine();
    }

    void WaveApp::DrawWaveTab(ApplicationCore& app)
    {
        bool flip = m_flipMode;
        if (UI::Checkbox("FLIP tank (stage 2)", &flip)) {
            SetFlipMode(app, flip);
        }
        if (m_flipMode) {
            m_flip.DrawUi(m_pushMs, m_paused);
            m_wind.DrawUi();
            return;
        }
        m_wind.DrawUi();
        UI::Separator();
        const OceanSurfaceStats& stats = m_ocean.Stats();
        UI::Text("FPS: %.1f  update %.2f ms  push %.2f ms", ImGui::GetIO().Framerate, m_updateMs, m_pushMs);
        UI::Text("min J %.3f  foam verts %u / %u", stats.minJacobian, stats.foamVertices, stats.vertices);
        UI::Checkbox("Pause", &m_paused);

        UI::Separator();
        float amp = m_amplitudeScale;
        if (UI::SliderFloat("Amplitude", &amp, 0.0f, 2.5f)) {
            ApplySetting("amp", std::to_string(amp));
        }
        float steep = m_steepnessScale;
        if (UI::SliderFloat("Steepness", &steep, 0.0f, 2.0f)) {
            ApplySetting("steep", std::to_string(steep));
        }

        UI::Separator();
        OceanSurfaceSettings& s = m_ocean.MutableSettings();
        UI::SliderFloat("Foam J threshold", &s.foamJacobian, 0.0f, 1.0f);
        UI::SliderFloat("Foam decay (s)", &s.foamDecay, 0.05f, 6.0f);
        UI::SliderFloat("Shore foam depth (m)", &s.shoreFoamDepth, 0.0f, 2.0f);
        UI::SliderFloat("Shoal depth (m)", &s.shoalDepth, 0.1f, 8.0f);
        RockFoamSettings& rf = m_rockFoam.MutableSettings();
        UI::Checkbox("Rock foam buffer", &rf.enabled);
        UI::SliderFloat("Rock foam range (m)", &rf.range, 0.1f, 5.0f);
        UI::SliderFloat("Rock foam decay (s)", &rf.decay, 0.1f, 8.0f);
        UI::Text("rock foam max %.2f  cells>0.5 %u  %.2f ms", m_rockFoam.Stats().maxFoam, m_rockFoam.Stats().foamCells,
            m_rockFoam.Stats().updateMs);
        int res = static_cast<int>(s.resolution);
        if (UI::SliderInt("Resolution", &res, 16, 256)) {
            ApplySetting("res", std::to_string(res));
        }
        UI::TextDisabled("CPU Gerstner mesh, vertices written in place each frame (no GPU ring yet).");
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Wave::WaveApp, 1280, 720, L"Wave Sample")
