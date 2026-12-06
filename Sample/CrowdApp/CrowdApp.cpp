#include "CrowdApp.h"
#include "ApplicationCore.h"
#include "ApplicationEntryPoint.h"
#include "Input/CameraInputBinding.h"
#include "Light/DefaultSunLight.h"
#include "Object/StaticModel.h"
#include "Application/RenderTypes/Materials.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "UI/ImGuiCoordinator.h"
#include "UI/UIVolume.h"
import Sasami.Common;
#include "imgui.h"

#include <windows.h>
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::Sample::Crowd
{
    namespace
    {
        constexpr uint32_t kInitialAgents = 5000;
        constexpr float kInitialHalfExtent = 30.0f;
        // The ground covers the largest placement extent the tabs offer (200 m). 257 samples give
        // 1.64 m cells; the hills rise about 6 m and the centre sample is at y = 0.
        constexpr float kGroundSize = 420.0f;
        constexpr uint32_t kGroundResolution = 257;
        constexpr float kGroundAmplitude = 6.0f;
        constexpr uint32_t kGroundSeed = 7;
        // Without an environment the skybox falls back to a 1x1 solid-colour cube.
        constexpr const char* kSkyboxPanoramaPath = "Assets/HDR/citrus_orchard_road_puresky_4k.hdr";

        SurfaceMaterial MakeGroundMaterial()
        {
            SurfaceMaterial material{};
            material.baseColor[0] = 0.36f;
            material.baseColor[1] = 0.42f;
            material.baseColor[2] = 0.30f;
            material.baseColor[3] = 1.0f;
            material.roughness = 0.9f;
            material.metallic = 0.0f;
            material.reflectionStrength = 0.0f;
            material.occlusionStrength = 1.0f;
            return material;
        }
    }

    void CrowdApp::OnInit(ApplicationCore& app)
    {
        m_app = &app;
        m_camera = app.CreateCameraObject();
        if (!m_camera || !app.SetMainCamera(m_camera)) {
            DebugLog("CrowdApp: camera setup failed.\n");
            app.RequestQuit();
            return;
        }
        m_camera->SetTarget(0.0f, 8.0f, -42.0f);
        m_camera->SetYawPitch(0.0f, 0.25f);
        m_camera->SetMoveSpeed(12.0f);
        m_sceneGeneration = app.GetSceneGeneration();

        StaticModel* ground = app.CreateStaticModel();
        if (!ground) {
            DebugLog("CrowdApp: ground model creation failed.\n");
            app.RequestQuit();
            return;
        }
        m_terrain.Generate(kGroundResolution, kGroundSize, kGroundAmplitude, kGroundSeed);
        ground->AddStaticMesh(m_terrain.BuildMesh(), MakeGroundMaterial());

        app.SetDirectionalLight(MakeDefaultSunLight());
        if (!app.LoadSkyboxAsync(kSkyboxPanoramaPath, ApplicationCore::SkyboxLoadFormat::HdrEquirect)) {
            DebugLog("CrowdApp: skybox load failed: invalid path for selected format.\n");
        }
        m_crowdPanel.Configure(kInitialAgents, kInitialHalfExtent, &m_terrain);
        m_instancePanel.SetTerrain(&m_terrain);
        m_foliagePanel.SetTerrain(&m_terrain);
        if (Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app)) {
            registry->Register("crowdapp.foliage",
                               "selftest | place [seed=N] [extent=E] | clear - trees, rocks and bushes on CrowdApp's terrain",
                               [this](const std::vector<std::string>& args) { return m_foliagePanel.Command(*m_app, args); });
            registry->Register("crowdapp.terrain",
                               "[crowd=0|1] - CrowdApp's height field; crowd=0 draws the crowd on y = 0 for comparison",
                               [this](const std::vector<std::string>& args) { return m_crowdPanel.TerrainCommand(*m_app, args); });
        }

        m_inputConnections = ConnectCameraInput([this]() { return m_camera; });

        ImGuiCoordinator& ui = ImGuiCoordinator::Instance();
        ui.RegisterTab("Crowd", "Crowd", "Crowd", [this]() {
            UI::Text("FPS: %.1f", ImGui::GetIO().Framerate);
            if (m_camera) {
                float speed = m_camera->MoveSpeed();
                if (UI::Volume("Move Speed", &speed, 0.5f, 60.0f)) {
                    m_camera->SetMoveSpeed(speed);
                }
            }
            UI::Separator();
            m_crowdPanel.Draw(*m_app);
        });
        ui.RegisterTab("Crowd", "Crowd", "Instances", [this]() { m_instancePanel.Draw(*m_app); });
        ui.RegisterTab("Crowd", "Crowd", "Foliage", [this]() { m_foliagePanel.Draw(*m_app); });
        ui.RegisterTab("Crowd", "Crowd", "Particle Fox", [this]() { m_particlePanel.Draw(*m_app); });
    }

    void CrowdApp::RefreshCameraAfterSceneLoad(ApplicationCore& app)
    {
        if (app.GetSceneGeneration() == m_sceneGeneration) {
            return;
        }
        m_sceneGeneration = app.GetSceneGeneration();
        m_camera = app.GetMainCamera();
        DebugLog("[CrowdApp] scene replaced; camera pointer refreshed\n");
    }

    void CrowdApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        RefreshCameraAfterSceneLoad(app);
        if (m_camera) {
            m_camera->Update(deltaTime);
        }
        m_crowdPanel.Tick(app);
    }

    void CrowdApp::OnRender(ApplicationCore& app)
    {
        RefreshCameraAfterSceneLoad(app);
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void CrowdApp::OnShutdown(ApplicationCore& app)
    {
        m_inputConnections.clear();
        app.ClearObjects();
        m_camera = nullptr;
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Crowd::CrowdApp, 1280, 720, L"Crowd Sample")
