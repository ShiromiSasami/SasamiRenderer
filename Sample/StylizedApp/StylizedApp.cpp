#include "StylizedApp.h"
#include "ApplicationCore.h"
#include "Application/RenderTypes/Materials.h"
#include "Object/SampleFloorBox.h"
#include "Light/DefaultSunLight.h"
#include "ApplicationEntryPoint.h"
#include "Input/CameraInputBinding.h"
#include "Input/InputSystem.h"
#include "Object/StaticModel.h"
#include "UI/ImGuiCoordinator.h"
#include "UI/UIVolume.h"
#include "UI/UIColor.h"
import Sasami.Common;
#include "imgui.h"

#include <windows.h>
#include <vector>
#include <boost/signals2/connection.hpp>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::Sample::Stylized
{
    namespace
    {
        constexpr const char* kSkyboxPanoramaPath = "Assets/HDR/citrus_orchard_road_puresky_4k.hdr";

        SurfaceMaterial MakeStylizedMaterial(float r, float g, float b, float roughness, float metallic)
        {
            SurfaceMaterial material = MakeOpaqueSurfaceMaterial(r, g, b, roughness, metallic);
            material.shadingModel = ShadingModel::StylizedPbr;
            return material;
        }
    }

    void StylizedApp::OnInit(ApplicationCore& app)
    {
        m_camera = app.CreateCameraObject();
        if (!m_camera) {
            DebugLog("StylizedApp: Camera object creation failed.\n");
            app.RequestQuit();
            return;
        }
        if (!app.SetMainCamera(m_camera)) {
            DebugLog("StylizedApp: SetMainCamera failed.\n");
            app.RequestQuit();
            return;
        }

        m_camera->SetTarget(m_camX, m_camY, m_camZ);
        m_camera->SetYawPitch(m_yaw, m_pitch);
        m_camera->SetMoveSpeed(4.0f);

        app.UseDefaultRenderNodePreset();
        app.SetDirectionalLight(MakeDefaultSunLight());

        // The sky gradient acts on the HDR skybox only, so load the panorama like PBRApp / CrowdApp.
        if (!app.LoadSkyboxAsync(kSkyboxPanoramaPath, ApplicationCore::SkyboxLoadFormat::HdrEquirect)) {
            DebugLog("StylizedApp: Skybox load failed: invalid path for selected format.\n");
        }

        StaticModel* floorModel = app.CreateStaticModel();
        if (!floorModel) {
            DebugLog("StylizedApp: Floor object creation failed.\n");
            app.RequestQuit();
            return;
        }
        AddSampleFloorBox(*floorModel, MakeStylizedMaterial(0.55f, 0.58f, 0.50f, 0.9f, 0.0f));

        // Front row dielectric spheres in a few hues, back row boxes and a metal sphere, so the terminator, the
        // shadow colour and the rim each have a surface to show on.
        const float sphereColours[4][3] = {
            { 0.85f, 0.30f, 0.25f }, { 0.95f, 0.75f, 0.30f }, { 0.30f, 0.65f, 0.40f }, { 0.30f, 0.45f, 0.85f },
        };
        for (int i = 0; i < 4; ++i) {
            StaticModel* sphereModel = app.CreateStaticModel();
            if (!sphereModel) {
                DebugLog("StylizedApp: Sphere object creation failed.\n");
                app.RequestQuit();
                return;
            }
            StaticModel::SphereDesc sphereDesc{};
            sphereDesc.radius   = 0.5f;
            sphereDesc.slices   = 64u;
            sphereDesc.stacks   = 32u;
            sphereDesc.material = MakeStylizedMaterial(sphereColours[i][0], sphereColours[i][1], sphereColours[i][2],
                                                       0.45f, 0.0f);
            sphereModel->AddSphere(sphereDesc);
            sphereModel->SetTranslation(-2.1f + 1.4f * static_cast<float>(i), 0.5f, 0.6f);
        }
        for (int i = 0; i < 2; ++i) {
            StaticModel* boxModel = app.CreateStaticModel();
            if (!boxModel) {
                DebugLog("StylizedApp: Box object creation failed.\n");
                app.RequestQuit();
                return;
            }
            StaticModel::BoxDesc boxDesc{};
            boxDesc.width    = 0.9f;
            boxDesc.height   = 1.2f + 0.6f * static_cast<float>(i);
            boxDesc.depth    = 0.9f;
            boxDesc.material = MakeStylizedMaterial(0.80f, 0.78f, 0.72f, 0.7f, 0.0f);
            boxModel->AddBox(boxDesc);
            boxModel->SetTranslation(i == 0 ? -1.6f : 1.6f, 0.5f * boxDesc.height, 2.4f);
        }
        StaticModel* metalModel = app.CreateStaticModel();
        if (!metalModel) {
            DebugLog("StylizedApp: Sphere object creation failed.\n");
            app.RequestQuit();
            return;
        }
        StaticModel::SphereDesc metalDesc{};
        metalDesc.radius   = 0.6f;
        metalDesc.slices   = 64u;
        metalDesc.stacks   = 32u;
        metalDesc.material = MakeStylizedMaterial(0.95f, 0.78f, 0.50f, 0.3f, 1.0f);
        metalModel->AddSphere(metalDesc);
        metalModel->SetTranslation(0.0f, 0.6f, 2.4f);

        m_inputConnections = ConnectCameraInput([this]() { return m_camera; });

        ImGuiCoordinator::Instance().RegisterTab("Stylized PBR", "Stylized", "Stylized PBR", [this, &app]() {
            if (!m_camera) { UI::TextDisabled("Camera unavailable."); return; }

            float speed = m_camera->MoveSpeed();
            if (UI::Volume("Move Speed", &speed, 0.1f, 30.0f)) {
                m_camera->SetMoveSpeed(speed);
            }

            UI::Separator();
            UI::Text("Shading (stylized)");
            auto stylized = app.GetStylizedPbrSettings();
            bool changed = false;
            changed |= UI::Volume("Terminator", &stylized.terminatorThreshold, 0.0f, 1.0f);
            changed |= UI::Volume("Terminator Softness", &stylized.terminatorSoftness, 0.0f, 0.5f);
            changed |= UI::Volume("Ramp Blend", &stylized.rampBlend, 0.0f, 1.0f);
            changed |= UI::Color3("Shadow Color", stylized.shadowColor);
            changed |= UI::Volume("Rim Strength", &stylized.rimStrength, 0.0f, 4.0f);
            changed |= UI::Volume("Rim Power", &stylized.rimPower, 0.5f, 16.0f);
            changed |= UI::Checkbox("Outline", &stylized.outline);
            if (changed) {
                app.SetStylizedPbrSettings(stylized);
            }

            UI::Separator();
            UI::Text("Colour grade (ASC CDL)");
            auto grade = app.GetColorGradingSettings();
            bool gradeChanged = UI::Checkbox("Enable Grade", &grade.enabled);
            // Same ranges as stylized.grade (a colour picker would cap them at 0..1).
            gradeChanged |= UI::SliderFloat3("Slope", grade.slope, 0.0f, 4.0f);
            gradeChanged |= UI::SliderFloat3("Offset", grade.offset, -1.0f, 1.0f);
            gradeChanged |= UI::SliderFloat3("Power", grade.power, 0.1f, 4.0f);
            gradeChanged |= UI::Volume("Saturation", &grade.saturation, 0.0f, 4.0f);
            if (gradeChanged) {
                app.SetColorGradingSettings(grade);
            }
            UI::TextDisabled("SDR output only (not applied with HDR10).");

            UI::Separator();
            UI::Text("Sky gradient");
            auto sky = app.GetSkyGradientSettings();
            bool skyChanged = UI::Checkbox("Enable Sky Gradient", &sky.enabled);
            // Linear HDR radiance (the default zenith is above 1), same 0..64 range as stylized.sky.
            skyChanged |= UI::DragFloat3("Zenith", sky.zenith, 0.01f, 0.0f, 64.0f);
            skyChanged |= UI::DragFloat3("Horizon", sky.horizon, 0.01f, 0.0f, 64.0f);
            skyChanged |= UI::DragFloat3("Ground", sky.ground, 0.01f, 0.0f, 64.0f);
            skyChanged |= UI::Volume("Sky Blend", &sky.blend, 0.0f, 1.0f);
            if (skyChanged) {
                app.SetSkyGradientSettings(sky);
            }
            UI::TextDisabled("Haze: render.fog (Volumetric fog) from the command line.");
        });
    }

    void StylizedApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        (void)app;
        if (m_camera) {
            m_camera->Update(deltaTime);
        }
    }

    void StylizedApp::OnRender(ApplicationCore& app)
    {
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void StylizedApp::OnShutdown(ApplicationCore& app)
    {
        m_inputConnections.clear();
        app.ClearObjects();
        m_camera = nullptr;
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Stylized::StylizedApp, 1280, 720, L"Stylized PBR Sample")
