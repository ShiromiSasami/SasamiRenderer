#include "FluidApp.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Debug/RemoteControl/FluidWindCommands.h"
#include "Application/Debug/RemoteControl/SmokeLookCommand.h"
#include "Application/Debug/FluidDiagnostics.h"
#include "Application/Debug/RemoteControl/VoxelCloudCommand.h"
#include "Application/Editor/EditorWindows.h"
#include "Application/Debug/WindEffectsOverlay.h"
#include "Application/Debug/WindFlowOverlay.h"
#include "ApplicationCore.h"
#include "Application/RenderTypes/Materials.h"
#include "Object/SampleFloorBox.h"
#include "Light/DefaultSunLight.h"
#include "ApplicationEntryPoint.h"
#include "Application/Debug/VoxelOccupancyViewer.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Input/CameraInputBinding.h"
#include "Input/InputSystem.h"
#include "Object/StaticModel.h"
#include "UI/ImGuiCoordinator.h"
#include "UI/UIButton.h"
#include "UI/UIIntVolume.h"
#include "UI/UIText.h"
#include "UI/UIVolume.h"
import Sasami.Common;
#include "imgui.h"

#include <windows.h>
#include <vector>
#include <algorithm>
#include <cmath>
#include <string>
#include <boost/signals2/connection.hpp>
#include "Application/UI/UIParts.h"
#include "Application/UI/UILayout.h"
#include "Application/RenderTypes/Graphics.h"
#include "Application/RenderTypes/Simulation.h"

namespace SasamiEngine::Sample::Fluid
{
    namespace
    {
        constexpr float kBistroOffsetX = 60.0f;
    }

    void FluidApp::OnInit(ApplicationCore& app)
    {
        m_camera = app.CreateCameraObject();
        if (!m_camera) {
            DebugLog("FluidApp: Camera object creation failed.\n");
            app.RequestQuit();
            return;
        }
        if (!app.SetMainCamera(m_camera)) {
            DebugLog("FluidApp: SetMainCamera failed.\n");
            app.RequestQuit();
            return;
        }

        m_camera->SetTarget(m_camX, m_camY, m_camZ);
        m_camera->SetYawPitch(m_yaw, m_pitch);
        m_camera->SetMoveSpeed(5.0f);
        m_camera->SetClipPlanes(0.0005f, 500.0f);

        app.UseDefaultRenderNodePreset();

        StaticModel* floorModel = app.CreateStaticModel();
        if (!floorModel) {
            DebugLog("FluidApp: Floor model creation failed.\n");
            app.RequestQuit();
            return;
        }

        AddSampleFloorBox(*floorModel, MakeOpaqueSurfaceMaterial(0.52f, 0.54f, 0.58f, 0.9f, 0.0f));

        app.FitFluidToSceneBounds(-6.0f, -6.0f, 6.0f, 6.0f, 0.0f);
        // Enabled by default: this app's whole purpose is demoing the fluid system.
        // The floor box is 0.2 tall centred at y = -0.1, so its top face is exactly y = 0. Leaving
        // the water there put an alpha-blended surface coplanar with an opaque one, which z-fights.
        app.SetFluidSurfaceHeight(0.05f);
        app.SetFluidSurfaceEnabled(true);

        // Set up directional light (sun)
        app.SetDirectionalLight(MakeDefaultSunLight());

        // Input bindings
        m_inputConnections = ConnectCameraInput([this]() { return m_camera; });

        RegisterBistroCommand(app);
        Application::Debug::RegisterFluidWindCommands(app);
        Application::Debug::RegisterSmokeLookCommand(app);
        Application::Debug::RegisterVoxelCloudCommand(app);
        // Wind tracers and wind effects (Voxel / Wind tab) also feel the tapped sources (W-4).
        Tools::GetDebugOverlays(app).GetWindFlowOverlay().SetDynamicWind(&app.GetDynamicWind());

        // UI window: one registered tab per page of the "Fluid" window.
        ImGuiCoordinator& ui = ImGuiCoordinator::Instance();
        ui.RegisterTab("Fluid", "Fluid", "Water", [this, &app]() { DrawWaterTab(app); });
        ui.RegisterTab("Fluid", "Fluid", "Smoke", [this, &app]() { DrawSmokeTab(app); });
        ui.RegisterTab("Fluid", "Fluid", "Wind", [this, &app]() { DrawWindTab(app); });
        // "Tap to blow": the gesture owns left clicks in the view while armed, so editor picking is
        // held off for that time.
        ui.RegisterOverlay([this, &app]() {
            Tools::GetEditorWindows(app).SetPickingSuppressed(m_windTap.IsArmed());
            Application::Simulation::DynamicWindSources& winds = app.GetDynamicWind();
            Application::Simulation::DynamicWindSource source;
            if (m_windTap.Update(app, source)) {
                winds.Add(source);
            }
            m_windOverlay.Draw(app, winds, m_windTap);
            if (m_showCurrentArrows) {
                m_windOverlay.DrawTargetCurrent(app, winds, 2.0f);
            }
        });
        // Voxel occupancy and the wind flow overlay live here rather than in PBRApp:
        // the projected wind is a fluid solve, so it belongs to the fluid sample.
        ui.RegisterTab("Fluid", "Fluid", "Voxel / Wind", [this, &app]() {
            DrawBistroControls(app);
            UI::Separator();
            UI::TextDisabled("1-bit occupancy of opaque static geometry (DX12 only).");
            Tools::GetDebugOverlays(app).GetVoxelViewer().DrawContents(app);
        });
    }

    void FluidApp::DrawWaterTab(ApplicationCore& app)
    {
        if (!m_camera) { UI::TextDisabled("Camera unavailable."); return; }

        // FPS
        UI::Text("FPS: %.1f", ImGui::GetIO().Framerate);

        // Camera position
        const auto& pos = m_camera->Transform().position;
        UI::Text("Pos: (%.2f, %.2f, %.2f)", pos.x, pos.y, pos.z);

        UI::Separator();

        float speed = m_camera->MoveSpeed();
        if (UI::Volume("Move Speed", &speed, 0.1f, 30.0f)) {
            m_camera->SetMoveSpeed(speed);
        }

        UI::Separator();
        float waveSpeed = app.GetFluidWaveSpeed();
        if (UI::Volume("Wave Speed", &waveSpeed, 0.5f, 20.0f)) {
            app.SetFluidWaveSpeed(waveSpeed);
        }
        float damping = app.GetFluidDamping();
        if (UI::Volume("Damping", &damping, 0.9f, 1.0f)) {
            app.SetFluidDamping(damping);
        }
        if (UI::Button("Inject Splash")) {
            app.InjectFluidSplash(0.0f, 0.0f, 1.0f, 2.0f);
        }

        Application::Debug::DrawFluidDebugParticles(app);
    }

    void FluidApp::DrawSmokeTab(ApplicationCore& app)
    {
        // Same knobs as the smoke.* debug commands; they stay available in every app.
        UI::TextDisabled("Grid-based smoke (GPU Gems ch.38). Its buffers are upload heaps, DX12 only.");

        bool enabled = app.GetSmokeEnabled();
        if (UI::Checkbox("Enable smoke (smoke)", &enabled)) {
            app.SetSmokeEnabled(enabled);
        }
        bool emitter = app.GetSmokeEmitterActive();
        if (UI::Checkbox("Emitter active", &emitter)) {
            app.SetSmokeEmitterActive(emitter);
        }

        int buoyancyMode = static_cast<int>(app.GetSmokeBuoyancyMode());
        bool modeChanged = UI::RadioButton("Buoyancy: density", &buoyancyMode, 0);
        ImGui::SameLine();
        modeChanged |= UI::RadioButton("temperature (Fedkiw 2001)", &buoyancyMode, 1);
        if (modeChanged) {
            app.SetSmokeBuoyancyMode(static_cast<Application::Graphics::SmokeBuoyancyMode>(buoyancyMode));
        }

        float vorticity = app.GetSmokeVorticity();
        if (UI::Volume("Vorticity", &vorticity, 0.0f, 10.0f)) {
            app.SetSmokeVorticity(vorticity);
        }
        int jacobi = static_cast<int>(app.GetSmokeJacobiIterations());
        if (UI::IntVolume("Jacobi iterations", &jacobi, 1, 200)) {
            app.SetSmokeJacobiIterations(static_cast<uint32_t>(jacobi));
        }

        // The sim normalises the direction and has no getter for it, so the panel keeps its own copy.
        float windStrength = app.GetSmokeWindStrength();
        bool windChanged = UI::DragFloat3("Wind direction", m_smokeWindDir, 0.01f, -1.0f, 1.0f);
        windChanged |= UI::Volume("Wind strength", &windStrength, 0.0f, 20.0f);
        if (windChanged) {
            app.SetSmokeWind(m_smokeWindDir[0], m_smokeWindDir[1], m_smokeWindDir[2], windStrength);
        }

        Application::Debug::DrawSmokeLookSection(app);

        UI::Separator();
        UI::Text("Grid %u x %u x %u  cell %.3f",
                 app.GetSmokeCountX(),
                 app.GetSmokeCountY(),
                 app.GetSmokeCountZ(),
                 app.GetSmokeCellSize());
        UI::Text("Origin (%.2f, %.2f, %.2f)",
                 app.GetSmokeOriginX(),
                 app.GetSmokeOriginY(),
                 app.GetSmokeOriginZ());
        UI::Text("Solid obstacles: %s (smoke.solid 1 local, or voxel.scene + smoke.solid 1; follows the scene)",
                 app.IsSmokeSolidActive() ? "on" : "off");
    }

    void FluidApp::DrawCameraWindowSection(ApplicationCore& app)
    {
        UI::SeparatorText("Wind around the camera");
        Debug::WindFlowOverlay& overlay = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        bool on = overlay.IsEnabled();
        const bool toggled = UI::Checkbox("Voxel wind (camera window)", &on);
        bool windChanged = UI::Volume("Wind speed (m/s)", &m_windSpeed, 0.5f, 40.0f);
        windChanged |= UI::Volume("Wind direction (deg, 0 = +x)", &m_windYawDeg, -180.0f, 180.0f);
        UI::Volume("Voxel size (m)", &m_windVoxelSize, 0.1f, 2.0f);
        UI::IntVolume("Chunk (voxels)", &m_windChunkVoxels, 8, 64);
        UI::IntVolume("Radius (chunks)", &m_windRadius, 0, 2);
        UI::Checkbox("Unit-wind basis (wind changes without re-solve, applies on rebuild)", &m_windBasis);
        const bool apply = on && UI::Button("Apply (rebuild)");
        const float yaw = m_windYawDeg * 3.14159265f / 180.0f;
        const float wind[3] = { m_windSpeed * std::cos(yaw), 0.0f, m_windSpeed * std::sin(yaw) };
        if (toggled || apply) {
            if (on) {
                Debug::WindFlowOverlaySettings settings;
                settings.wind[0] = wind[0];
                settings.wind[2] = wind[2];
                settings.streamVoxelSize = m_windVoxelSize;
                settings.streamChunkVoxels = static_cast<uint32_t>(m_windChunkVoxels);
                settings.streamRadius = static_cast<uint32_t>(m_windRadius);
                settings.windBasis = m_windBasis;
                m_windMessage = overlay.Enable(app, settings);
            } else {
                overlay.Disable();
                m_windMessage.clear();
            }
        } else if (windChanged && overlay.IsEnabled()) {
            // Speed / direction apply live: composed from the basis, else re-projected in the background.
            m_windMessage = overlay.SetWind(wind);
        }
        UI::TextDisabled("Voxelizes the chunks around the camera in the background and projects the wind there.");
        UI::TextDisabled("An area without geometry gets the plain wind. Radius 2 takes seconds per window.");
        if (overlay.IsEnabled()) {
            if (!overlay.HasField()) {
                UI::Text("State: building the first window...");
            } else if (overlay.IsStreamWindow()) {
                const Application::Simulation::VoxelGridDesc& desc = overlay.Desc();
                UI::Text("State: ready  window %u x %u x %u voxels (%.0f x %.0f x %.0f m)", desc.dimX, desc.dimY, desc.dimZ,
                         desc.dimX * desc.voxelSize, desc.dimY * desc.voxelSize, desc.dimZ * desc.voxelSize);
            } else {
                UI::Text("State: ready (voxel.scene grid)");
            }
        }
        if (!m_windMessage.empty() && m_windMessage.rfind("ERR", 0) == 0) {
            UI::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "%s", m_windMessage.c_str());
        }
        if (overlay.IsEnabled()) {
            Tools::GetDebugOverlays(app).GetWindEffectsOverlay().DrawControls(app);
        }
    }

    void FluidApp::DrawWindTab(ApplicationCore& app)
    {
        DrawCameraWindowSection(app);
        UI::SeparatorText("Tapped wind sources");
        Application::Simulation::DynamicWindSources& winds = app.GetDynamicWind();
        bool armed = m_windTap.IsArmed();
        if (UI::Checkbox("Tap to blow (left click / drag in the view)", &armed)) {
            m_windTap.SetArmed(armed);
        }
        UI::TextDisabled("Tap: blow along the view ray (down onto the water too). Drag: blow along the drag, longer = stronger.");

        Application::Input::WindTapGesture::Settings& settings = m_windTap.GetSettings();
        UI::Volume("Radius (m)", &settings.radius, 0.2f, 6.0f);
        UI::Volume("Speed (m/s)", &settings.speed, 0.5f, 30.0f);
        UI::Volume("Lifetime (s, 0 = permanent)", &settings.lifetime, 0.0f, 10.0f);
        UI::Volume("Height above water (m)", &settings.lift, 0.0f, 3.0f);

        UI::SeparatorText("Sources");
        uint32_t removeId = 0;
        for (const Application::Simulation::DynamicWindSource& s : winds.Sources()) {
            const float speed = std::sqrt(s.velocity[0] * s.velocity[0] + s.velocity[1] * s.velocity[1] + s.velocity[2] * s.velocity[2]);
            ImGui::PushID(static_cast<int>(s.id));
            if (UI::SmallButton("x")) {
                removeId = s.id;
            }
            ImGui::SameLine();
            if (s.lifetime > 0.0f) {
                UI::Text("#%u  %.1f m/s  r %.1f  %.1f / %.1f s", s.id, speed, s.radius, s.age, s.lifetime);
            } else {
                UI::Text("#%u  %.1f m/s  r %.1f  permanent", s.id, speed, s.radius);
            }
            ImGui::PopID();
        }
        if (removeId != 0) {
            winds.Remove(removeId);
        }
        if (winds.Empty()) {
            UI::TextDisabled("none (max %u)", Application::Simulation::DynamicWindSources::MAX_SOURCES);
        } else if (UI::Button("Clear all")) {
            winds.Clear();
        }
        UI::TextDisabled("Smoke follows these sources and the Smoke tab's ambient wind.");

        UI::SeparatorText("Water current");
        Application::Graphics::FluidCurrentSettings current = app.GetFluidCurrentSettings();
        bool currentChanged = UI::Checkbox("Water follows the wind", &current.enabled);
        currentChanged |= UI::Volume("Gain (x 3% of wind)", &current.gain, 0.0f, 30.0f);
        currentChanged |= UI::Volume("Response time tau (s)", &current.tau, 0.1f, 10.0f);
        if (currentChanged) {
            app.SetFluidCurrentSettings(current);
        }
        UI::Checkbox("Show target current (blue arrows, 2 s of drift)", &m_showCurrentArrows);
        UI::TextDisabled("Surface drift ~3%% of the wind (Keulegan 1951, Wu 1983); ripples are carried along it.");

        UI::SeparatorText("Wind pressure on the water");
        Application::Graphics::FluidWindWaveSettings waves = app.GetFluidWindWaveSettings();
        bool wavesChanged = UI::Checkbox("Wind pushes the surface", &waves.enabled);
        wavesChanged |= UI::Volume("Pressure gain", &waves.gain, 0.0f, 100.0f);
        wavesChanged |= UI::Volume("Gust ripples", &waves.gust, 0.0f, 0.5f);
        if (wavesChanged) {
            app.SetFluidWindWaveSettings(waves);
        }
        UI::TextDisabled("Downward wind dents the water (p = 0.5 rho v^2); horizontal wind ruffles it (Phillips 1957).");

        UI::SeparatorText("Water fog");
        Application::Graphics::WaterFogSettings fog = app.GetWaterFogSettings();
        bool fogOn = fog.enabled;
        if (UI::Checkbox("Fog sheet on the water", &fogOn)) {
            Application::Debug::SetWaterFogEnabled(app, fogOn);
            fog = app.GetWaterFogSettings();
        }
        bool fogChanged = UI::Volume("Fog density (1/m)", &fog.density, 0.0f, 5.0f);
        fogChanged |= UI::Volume("Fog height (m)", &fog.height, 0.05f, 2.0f);
        fogChanged |= UI::Volume("Generation rate (/s)", &fog.rate, 0.0f, 2.0f);
        fogChanged |= UI::Volume("Fade time tau (s)", &fog.tau, 0.5f, 20.0f);
        fogChanged |= UI::Volume("Patchiness", &fog.noise, 0.0f, 1.0f);
        if (fogChanged) {
            app.SetWaterFogSettings(fog);
        }
        UI::TextDisabled("2D stable fluid (Stam 1999) on the water, blown by the same wind; drawn by the volumetric fog.");
    }

    void FluidApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        (void)app;
        if (m_camera) {
            m_camera->Update(deltaTime);
        }
    }

    void FluidApp::OnRender(ApplicationCore& app)
    {
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void FluidApp::OnShutdown(ApplicationCore& app)
    {
        m_inputConnections.clear();
        m_windTap.SetArmed(false);
        Application::Debug::ShutdownVoxelCloudCommand();
        Tools::GetEditorWindows(app).SetPickingSuppressed(false);
        app.GetDynamicWind().Clear();
        Tools::GetDebugOverlays(app).GetWindFlowOverlay().SetDynamicWind(nullptr);
        app.ClearObjects();
        m_camera = nullptr;
        m_bistroModel = nullptr;
    }

    bool FluidApp::LoadBistro(ApplicationCore& app, std::string& error)
    {
        if (m_bistroModel) {
            return true;
        }
        StaticModel* model = app.CreateStaticModel();
        if (!model) {
            error = "static model creation failed";
            return false;
        }
        // Synchronous, as in PBRApp: parsing this FBX on a worker thread kills the process.
        if (!model->LoadModel(BISTRO_EXTERIOR_PATH, StaticModel::ModelFormat::Fbx, 1.0f)) {
            app.DeleteObject(model);
            error = std::string("load failed: Assets/") + BISTRO_EXTERIOR_PATH;
            return false;
        }
        // Same +X offset as PBRApp, which also keeps the water pool at the origin clear.
        model->SetTranslation(kBistroOffsetX, 0.0f, 0.0f);
        m_bistroModel = model;
        return true;
    }

    void FluidApp::DrawBistroControls(ApplicationCore& app)
    {
        if (m_bistroModel) {
            UI::Text("Bistro loaded at x=%.0f (fluid.bistro)", kBistroOffsetX);
            return;
        }
        if (UI::Button("Load Bistro")) {
            m_bistroError.clear();
            LoadBistro(app, m_bistroError);
        }
        ImGui::SameLine();
        UI::TextDisabled("blocks a few seconds; obstacles for voxel/wind/smoke");
        if (!m_bistroError.empty()) {
            UI::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "Error: %s", m_bistroError.c_str());
        }
    }

    void FluidApp::RegisterBistroCommand(ApplicationCore& app)
    {
        Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
        if (!registry) {
            return;
        }
        // The lambda captures this; FluidApp outlives the registry (ApplicationEntryPoint.h
        // declares the application before ApplicationCore).
        registry->Register("fluid.bistro",
            "- load the Bistro exterior (sync) at x=60 as fluid/wind obstacles; no-op if already loaded",
            [this, &app](const std::vector<std::string>&) -> std::string {
                const bool already = m_bistroModel != nullptr;
                std::string error;
                if (!LoadBistro(app, error)) {
                    return "ERR " + error;
                }
                return already ? "OK bistro already loaded" : "OK bistro loaded offsetX=60";
            });
    }

}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Fluid::FluidApp, 1280, 720, L"Fluid Sample")
