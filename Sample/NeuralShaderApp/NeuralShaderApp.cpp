#include "NeuralShaderApp.h"
#include "ApplicationCore.h"
#include "Common/Materials/SurfaceMaterialFactory.h"
#include "Object/SampleFloorBox.h"
#include "Light/DefaultSunLight.h"
#include "ApplicationEntryPoint.h"
#include "Input/CameraInputBinding.h"
#include "Input/InputSystem.h"
#include "Object/StaticModel.h"
#include "Common/Materials/SurfaceMaterial.h"
#include "UI/ImGuiCoordinator.h"
#include "UI/UIVolume.h"
#include "Common/Tools/DebugOutput.h"
#include "Common/Math/MathUtil.h"
#include "imgui.h"

#include <windows.h>
#include <algorithm>
#include <vector>
#include <boost/signals2/connection.hpp>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::Sample::NeuralShader
{
    namespace
    {
        // `render.brdf` bits (LightSystem::SetDirectionalBrdfApprox): exact terms vs the MLP of PBR_NeuralBrdf.hlsli.
        constexpr uint32_t BRDF_EXACT = 0u;
        constexpr uint32_t BRDF_NEURAL = 16u;
        constexpr int SPHERE_COLUMNS = 6;
    }

    void NeuralShaderApp::OnInit(ApplicationCore& app)
    {
        m_camera = app.CreateCameraObject();
        if (!m_camera) {
            DebugLog("NeuralShaderApp: Camera object creation failed.\n");
            app.RequestQuit();
            return;
        }
        if (!app.SetMainCamera(m_camera)) {
            DebugLog("NeuralShaderApp: SetMainCamera failed.\n");
            app.RequestQuit();
            return;
        }

        m_camera->SetTarget(m_camX, m_camY, m_camZ);
        m_camera->SetYawPitch(m_yaw, m_pitch);
        m_camera->SetMoveSpeed(4.0f);

        app.UseDefaultRenderNodePreset();

        // Set up directional light (sun)
        app.SetDirectionalLight(MakeDefaultSunLight());

        StaticModel* floorModel = app.CreateStaticModel();
        if (!floorModel) {
            DebugLog("NeuralShaderApp: Floor object creation failed.\n");
            app.RequestQuit();
            return;
        }
        AddSampleFloorBox(*floorModel, MakeOpaqueSurfaceMaterial(0.52f, 0.54f, 0.58f, 0.9f, 0.0f));

        // Roughness grows left to right (0.05 .. 1); front row dielectric, back row metal. The MLP is least
        // accurate on the sharp low-roughness lobes, so the left spheres show the error first.
        for (int row = 0; row < 2; ++row) {
            for (int col = 0; col < SPHERE_COLUMNS; ++col) {
                StaticModel* sphereModel = app.CreateStaticModel();
                if (!sphereModel) {
                    DebugLog("NeuralShaderApp: Sphere object creation failed.\n");
                    app.RequestQuit();
                    return;
                }
                const float roughness = 0.05f + 0.95f * static_cast<float>(col) / (SPHERE_COLUMNS - 1);
                StaticModel::SphereDesc sphereDesc{};
                sphereDesc.radius   = 0.45f;
                sphereDesc.slices   = 64u;
                sphereDesc.stacks   = 32u;
                sphereDesc.material = row == 0 ? MakeOpaqueSurfaceMaterial(0.75f, 0.35f, 0.85f, roughness, 0.0f)
                                               : MakeOpaqueSurfaceMaterial(0.95f, 0.75f, 0.45f, roughness, 1.0f);
                sphereModel->AddSphere(sphereDesc);
                sphereModel->SetTranslation(-2.75f + 1.1f * static_cast<float>(col), 0.45f,
                                            0.5f + 1.2f * static_cast<float>(row));
            }
        }

        // Start on the MLP: this sample exists to show it. `render.brdf exact|neural` switches from the CLI too.
        app.SetDirectionalBrdfApprox(BRDF_NEURAL);

        // Input bindings
        m_inputConnections = ConnectCameraInput([this]() { return m_camera; });

        // UI window
        ImGuiCoordinator::Instance().RegisterTab("Neural Shader", "Neural", "Neural Shader", [this, &app]() {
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
            // Directional-light specular D * Vis * F: exact GGX terms or the MLP (6 -> 32 -> 32 -> 2, plain HLSL).
            // render.brdf vis / fresnel / approx show as "Analytic approx"; picking it keeps those bits.
            const uint32_t bits = app.GetDirectionalBrdfApprox();
            int mode = (bits & BRDF_NEURAL) != 0 ? 1 : (bits != BRDF_EXACT ? 2 : 0);
            if (UI::Combo("Directional specular", &mode, "Exact GGX\0Neural MLP\0Analytic approx\0") && mode != 2) {
                app.SetDirectionalBrdfApprox(mode == 1 ? BRDF_NEURAL : BRDF_EXACT);
            }
            UI::TextDisabled("Left = low roughness. Front row dielectric, back row metal.");
        });
    }

    void NeuralShaderApp::OnUpdate(ApplicationCore& app, float deltaTime)
    {
        (void)app;
        if (m_camera) {
            m_camera->Update(deltaTime);
        }
    }

    void NeuralShaderApp::OnRender(ApplicationCore& app)
    {
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void NeuralShaderApp::OnShutdown(ApplicationCore& app)
    {
        app.SetDirectionalBrdfApprox(BRDF_EXACT);
        m_inputConnections.clear();
        app.ClearObjects();
        m_camera = nullptr;
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::NeuralShader::NeuralShaderApp, 1280, 720, L"Neural Shader Sample")
