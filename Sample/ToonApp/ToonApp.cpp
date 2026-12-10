#include "ToonApp.h"
#include "ApplicationCore.h"
#include "Light/DefaultSunLight.h"
#include "ApplicationEntryPoint.h"
#include "Input/CameraInputBinding.h"
#include "Input/InputSystem.h"
#include "Object/StaticModel.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/RenderTypes/Materials.h"
#include "UI/ImGuiCoordinator.h"
#include "UI/UIVolume.h"
#include "UI/UIColor.h"
import Sasami.Common;
#include "imgui.h"

#include <windows.h>
#include <vector>
#include <algorithm>
#include <boost/signals2/connection.hpp>
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"
#include "Application/UI/UIParts.h"
#include "Application/RenderTypes/Effects.h"

namespace SasamiEngine::Sample::Toon
{
    namespace
    {
        // Every surface in this sample opts into ShadingModel::Toon; that is the whole point of
        // the sample. Roughness/metallic are still set because the GBuffer carries them and the
        // scene should stay meaningful if someone flips a material back to Standard to compare.
        SurfaceMaterial MakeToonMaterial(float r, float g, float b)
        {
            SurfaceMaterial material{};
            material.baseColor[0] = r;
            material.baseColor[1] = g;
            material.baseColor[2] = b;
            material.baseColor[3] = 1.0f;
            material.roughness = 0.6f;
            material.metallic = 0.0f;
            material.reflectionStrength = 0.0f; // cel surfaces should not pick up reflections
            material.occlusionStrength = 1.0f;
            material.shadingModel = ShadingModel::Toon;
            return material;
        }
    }

    void ToonApp::OnInit(ApplicationCore& app)
    {
        m_app = &app;
        m_camera = app.CreateCameraObject();
        if (!m_camera) {
            DebugLog("ToonApp: Camera object creation failed.\n");
            app.RequestQuit();
            return;
        }
        if (!app.SetMainCamera(m_camera)) {
            DebugLog("ToonApp: SetMainCamera failed.\n");
            app.RequestQuit();
            return;
        }

        m_camera->SetTarget(m_camX, m_camY, m_camZ);
        m_camera->SetYawPitch(m_yaw, m_pitch);
        m_camera->SetMoveSpeed(4.0f);
        m_sceneGeneration = app.GetSceneGeneration();

        app.UseToonRenderNodePreset();

        StaticModel* floorModel = app.CreateStaticModel();
        if (!floorModel) {
            DebugLog("ToonApp: Floor model creation failed.\n");
            app.RequestQuit();
            return;
        }
        StaticModel::BoxDesc floorDesc{};
        floorDesc.width = 12.0f;
        floorDesc.height = 0.2f;
        floorDesc.depth = 12.0f;
        floorDesc.material = MakeToonMaterial(0.62f, 0.66f, 0.72f);
        floorModel->AddBox(floorDesc);
        floorModel->SetTranslation(0.0f, -0.1f, 0.5f);

        StaticModel* boxModel = app.CreateStaticModel();
        if (!boxModel) {
            DebugLog("ToonApp: Box model creation failed.\n");
            app.RequestQuit();
            return;
        }
        StaticModel::BoxDesc boxDesc{};
        boxDesc.width = 1.2f;
        boxDesc.height = 1.2f;
        boxDesc.depth = 1.2f;
        boxDesc.material = MakeToonMaterial(0.92f, 0.42f, 0.48f);
        boxModel->AddBox(boxDesc);
        boxModel->SetTranslation(-1.6f, 0.6f, 0.5f);

        // Spheres carry the sample: a box only ever shows one flat band per face, so the
        // quantized terminator and the rim are only legible on curved geometry.
        struct SpherePlacement { float x, y, z, radius, r, g, b; };
        static const SpherePlacement kSpheres[] = {
            {  0.6f, 0.85f,  0.2f, 0.85f, 0.35f, 0.62f, 0.92f },
            {  2.4f, 0.55f, -0.9f, 0.55f, 0.98f, 0.82f, 0.35f },
            { -0.4f, 0.40f, -2.0f, 0.40f, 0.55f, 0.88f, 0.60f },
        };
        for (const SpherePlacement& p : kSpheres) {
            StaticModel* sphere = app.CreateStaticModel();
            if (!sphere) {
                DebugLog("ToonApp: Sphere model creation failed.\n");
                continue;
            }
            StaticModel::SphereDesc sphereDesc{};
            sphereDesc.radius = p.radius;
            sphereDesc.material = MakeToonMaterial(p.r, p.g, p.b);
            sphere->AddSphere(sphereDesc);
            sphere->SetTranslation(p.x, p.y, p.z);
        }

        // Character on the floor in front of the shapes (right of the green sphere), facing the camera.
        m_character.Spawn(app, 1.2f, 0.0f, -2.8f);
        if (Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app)) {
            registry->Register("toon.character",
                               "[sway=0|1] [time=<s>] - the skinned toon character: look-at sway and the head frame it pushes",
                               [this](const std::vector<std::string>& args) { return m_character.Command(args); });
        }

        // Set up directional light (sun)
        // Much lower than a PBR scene would use. Measured at 1.1: every toon surface landed
        // at 195-216/255, inside the tonemapper's shoulder, where its highlight desaturation
        // pulled the base colours to neutral grey and squashed the lit and shadow bands to
        // within 2/255 of each other. The banding only reads once the mid tones sit lower.
        app.SetDirectionalLight(MakeDefaultSunLight(0.5f));

        // Input bindings
        m_inputConnections = ConnectCameraInput([this]() { return m_camera; });

        // UI window
        ImGuiCoordinator::Instance().RegisterTab("Toon Shading", "Toon", "Toon Shading", [this]() {
            if (!m_camera) { UI::TextDisabled("Camera unavailable."); return; }

            // Camera position
            const auto& pos = m_camera->Transform().position;
            UI::Text("Pos: (%.2f, %.2f, %.2f)", pos.x, pos.y, pos.z);

            UI::Separator();

            float speed = m_camera->MoveSpeed();
            if (UI::Volume("Move Speed", &speed, 0.1f, 30.0f)) {
                m_camera->SetMoveSpeed(speed);
            }

            UI::Separator();
            UI::Text("Cel Shading");
            UI::TextDisabled("Global: applies to every ShadingModel::Toon surface.");

            Application::Effects::ToonSettings toon = m_app->GetToonSettings();
            bool changed = false;
            changed |= UI::Volume("Bands", &toon.bandCount, 1.0f, 8.0f, "%.0f");
            changed |= UI::Volume("Band Softness", &toon.bandSoftness, 0.0f, 0.25f);
            changed |= UI::Volume("Specular Threshold", &toon.specularThreshold, 0.0f, 1.0f);
            changed |= UI::Volume("Specular Softness", &toon.specularSoftness, 0.0f, 0.2f);
            changed |= UI::Volume("Specular Intensity", &toon.specularIntensity, 0.0f, 2.0f);
            changed |= UI::Volume("Rim Strength", &toon.rimStrength, 0.0f, 1.5f);
            changed |= UI::Volume("Rim Power", &toon.rimPower, 0.5f, 8.0f);
            changed |= UI::Volume("Shadow Floor", &toon.shadowFloor, 0.0f, 0.8f);
            changed |= UI::Color3("Shadow Tint", toon.shadowTint);
            // P2 shadow halftone: ink on the shadow side only, denser toward the shadow floor (0 = off).
            changed |= UI::Volume("Halftone Strength", &toon.halftoneStrength, 0.0f, 1.0f);
            if (toon.halftoneStrength > 0.0f) {
                changed |= UI::Volume("Halftone Cell (px)", &toon.halftoneCellPx, 2.0f, 32.0f, "%.1f");
                changed |= UI::Volume("Halftone Angle (deg)", &toon.halftoneAngleDeg, 0.0f, 180.0f, "%.0f");
                bool lines = toon.halftoneMode > 0.5f;
                if (UI::Checkbox("Halftone Lines (off = dots)", &lines)) {
                    toon.halftoneMode = lines ? 1.0f : 0.0f;
                    changed = true;
                }
            }
            changed |= UI::Volume("Ambient Scale", &toon.ambientScale, 0.0f, 1.0f);
            changed |= UI::Volume("Outline Width", &toon.outlineWidth, 0.0f, 0.1f, "%.4f");
            changed |= UI::Color3("Outline Color", toon.outlineColor);
            changed |= UI::Volume("Depth Rim Width (px@1m)", &toon.depthRimWidth, 0.0f, 40.0f, "%.1f");
            changed |= UI::Volume("Depth Rim Threshold", &toon.depthRimThreshold, 0.01f, 2.0f);
            changed |= UI::Volume("Depth Rim Strength", &toon.depthRimStrength, 0.0f, 2.0f);
            if (changed) {
                m_app->SetToonSettings(toon);
            }

            // Watercolor post-process (render.watercolor). Off by default; a screen-space look over the
            // whole frame, so it is not limited to toon surfaces.
            UI::Separator();
            UI::Text("Watercolor");
            Application::Effects::WatercolorSettings watercolor = m_app->GetWatercolorSettings();
            bool watercolorChanged = UI::Checkbox("Enable Watercolor", &watercolor.enabled);
            if (watercolor.enabled) {
                watercolorChanged |= UI::Volume("Pigment Density", &watercolor.density, 0.0f, 1.0f);
                watercolorChanged |= UI::Volume("Edge Darkening", &watercolor.edgeDarkening, 0.0f, 3.0f);
                watercolorChanged |= UI::Volume("Edge Width (px)", &watercolor.edgeWidthPx, 0.5f, 8.0f, "%.1f");
                watercolorChanged |= UI::Volume("Granulation", &watercolor.granulation, 0.0f, 3.0f);
                // Kuwahara radius > 0 replaces the bleed, so the bleed sliders are hidden meanwhile.
                watercolorChanged |= UI::Volume("Kuwahara Radius (px)", &watercolor.kuwaharaRadiusPx, 0.0f, 12.0f, "%.1f");
                if (watercolor.kuwaharaRadiusPx > 0.0f) {
                    watercolorChanged |= UI::Volume("Kuwahara Sharpness", &watercolor.kuwaharaSharpness, 1.0f, 16.0f, "%.1f");
                } else {
                    watercolorChanged |= UI::Volume("Bleed", &watercolor.bleed, 0.0f, 1.0f);
                    watercolorChanged |= UI::Volume("Bleed Radius (px)", &watercolor.bleedRadiusPx, 0.0f, 64.0f, "%.1f");
                    watercolorChanged |= UI::Volume("Bleed Depth Step", &watercolor.bleedDepth, 0.0f, 0.2f, "%.3f");
                }
                watercolorChanged |= UI::Volume("Paper Cell (px)", &watercolor.paperScalePx, 0.5f, 12.0f, "%.1f");
                watercolorChanged |= UI::Volume("Paper Shade", &watercolor.paperShade, 0.0f, 0.5f);
                watercolorChanged |= UI::Color3("Paper Color", watercolor.paperColor);
                watercolorChanged |= UI::Volume("Wobble (px)", &watercolor.wobblePx, 0.0f, 16.0f, "%.1f");
                watercolorChanged |= UI::Volume("Wobble Scale (px)", &watercolor.wobbleScalePx, 1.0f, 200.0f, "%.0f");
                watercolorChanged |= UI::Volume("Dry Brush", &watercolor.dryBrush, 0.0f, 1.0f);
            }
            if (watercolorChanged) {
                m_app->SetWatercolorSettings(watercolor);
            }
        });
    }

    void ToonApp::RefreshCameraAfterSceneLoad(ApplicationCore& app)
    {
        if (app.GetSceneGeneration() == m_sceneGeneration) {
            return;
        }
        m_sceneGeneration = app.GetSceneGeneration();
        m_camera = app.GetMainCamera();
        DebugLog("[ToonApp] scene replaced; camera pointer refreshed\n");
    }

    void ToonApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        RefreshCameraAfterSceneLoad(app);
        if (m_camera) {
            m_camera->Update(deltaTime);
        }
        m_character.Tick(app, deltaTime);
    }

    void ToonApp::OnRender(ApplicationCore& app)
    {
        // Debug-pipe commands drain after OnUpdate, and the UI reads m_camera.
        RefreshCameraAfterSceneLoad(app);
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void ToonApp::OnShutdown(ApplicationCore& app)
    {
        m_inputConnections.clear();
        app.ClearObjects();
        m_camera = nullptr;
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::Toon::ToonApp, 1280, 720, L"Toon Shading Sample")
