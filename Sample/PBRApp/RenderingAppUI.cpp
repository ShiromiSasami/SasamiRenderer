// ImGui panel definitions are a separate responsibility from RenderingApp's lifecycle
// (init/update/shutdown) and session-persistence logic, so RegisterUI and the helpers it
// alone uses were split out of RenderingApp.cpp into this file.

#include "RenderingApp.h"
#include "Application/Tools/AppTools.h"
#include "RenderingAppProbeGrid.h"
#include "ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Editor/DirectionalLightGizmo.h"
#include "Object/StaticModel.h"
#include "UI/ImGuiCoordinator.h"
#include "UI/UITab.h"
#include "UI/UIText.h"
#include "UI/UIButton.h"
#include "UI/UIVolume.h"
#include "UI/UIIntVolume.h"
#include "UI/UIColor.h"
#include "UI/UILayout.h"
#include "UI/UIGate.h"
import Sasami.Common;
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>
#include "Application/UI/UIParts.h"
#include "Application/RenderTypes/Graphics.h"

namespace SasamiEngine::Sample::PBR
{
    namespace
    {
        const char* ToGIBakeStateLabel(Application::Graphics::GIBakeState state)
        {
            switch (state) {
            case Application::Graphics::GIBakeState::Idle: return "Idle";
            case Application::Graphics::GIBakeState::Baking: return "Baking";
            case Application::Graphics::GIBakeState::Completed: return "Completed";
            case Application::Graphics::GIBakeState::Continuous: return "Continuous (DDGI)";
            case Application::Graphics::GIBakeState::WaitingForProbeGrid: return "Waiting for probe grid";
            case Application::Graphics::GIBakeState::WaitingForBvh: return "Waiting for software ray tracing BVH buffers";
            case Application::Graphics::GIBakeState::Failed: return "Failed";
            default: return "Unknown";
            }
        }

        void DrawGIBakeStatus(const Application::Graphics::GIBakeStatus& status)
        {
            const float progress = std::clamp(status.progress, 0.0f, 1.0f);
            char progressText[64]{};
            std::snprintf(progressText, sizeof(progressText), "%.1f%%", progress * 100.0f);

            UI::Text("State: %s", ToGIBakeStateLabel(status.state));
            UI::TextDisabled("Phase: %s", status.currentPhase[0] ? status.currentPhase : "(none)");
            UI::TextDisabled("Scene: %u instances / %u triangles, versions %llu/%llu/%llu",
                             status.sceneInstances,
                             status.sceneTriangles,
                             static_cast<unsigned long long>(status.sceneGeometryVersion),
                             static_cast<unsigned long long>(status.sceneMaterialVersion),
                             static_cast<unsigned long long>(status.sceneInstanceVersion));
            ImGui::ProgressBar(progress, {-1.f, 0.f}, progressText);
            UI::TextDisabled("Probes: %u / %u", status.completedProbes, status.totalProbes);
            UI::TextDisabled("Step: %u probes/frame, remaining: %u frame(s)",
                             status.probesPerStep,
                             status.estimatedFramesRemaining);
            if (status.stalledFrames > 0u) {
                UI::TextDisabled("Stalled: %u frame(s)", status.stalledFrames);
            }

            if (status.state == Application::Graphics::GIBakeState::WaitingForBvh) {
                UI::TextColored({1.f, 0.6f, 0.2f, 1.f},
                                   "Waiting: software ray tracing BVH GPU buffers are not ready.");
                if (status.bvhMissingMask != 0u) {
                    UI::TextDisabled("Missing BVH buffers:");
                    if ((status.bvhMissingMask & Application::Graphics::GI_BVH_MISSING_SWRT_NOT_INITIALIZED) != 0u) {
                        UI::BulletText("software ray tracer is not initialized");
                    }
                    if ((status.bvhMissingMask & Application::Graphics::GI_BVH_MISSING_BVH_NODES) != 0u) {
                        UI::BulletText("bvhNodes");
                    }
                    if ((status.bvhMissingMask & Application::Graphics::GI_BVH_MISSING_TRIANGLES) != 0u) {
                        UI::BulletText("triangles");
                    }
                    if ((status.bvhMissingMask & Application::Graphics::GI_BVH_MISSING_MESH_INFO) != 0u) {
                        UI::BulletText("meshInfo");
                    }
                    if ((status.bvhMissingMask & Application::Graphics::GI_BVH_MISSING_INSTANCES) != 0u) {
                        UI::BulletText("instances");
                    }
                    if ((status.bvhMissingMask & Application::Graphics::GI_BVH_MISSING_TLAS_NODES) != 0u) {
                        UI::BulletText("tlasNodes");
                    }
                    if ((status.bvhMissingMask & Application::Graphics::GI_BVH_MISSING_MATERIALS) != 0u) {
                        UI::BulletText("materials");
                    }
                }
            } else if (status.state == Application::Graphics::GIBakeState::WaitingForProbeGrid) {
                UI::TextColored({1.f, 0.6f, 0.2f, 1.f},
                                   "Waiting: GI probe grid is not initialized.");
            } else if (status.state == Application::Graphics::GIBakeState::Failed) {
                UI::TextColored({1.f, 0.3f, 0.3f, 1.f},
                                   "Failed: check the debug output for the dispatch/reallocation error.");
            }

            UI::SeparatorText("Bake log");
            if (status.logCount == 0u) {
                UI::TextDisabled("(no bake events)");
            } else {
                ImGui::BeginChild("GIBakeLog", ImVec2(0.0f, 150.0f), ImGuiChildFlags_Borders);
                const uint32_t first = status.logCount > Application::Graphics::GIBakeStatus::kLogCapacity
                    ? status.logCount - Application::Graphics::GIBakeStatus::kLogCapacity
                    : 0u;
                for (uint32_t i = first; i < status.logCount; ++i) {
                    const auto& entry = status.logEntries[i];
                    UI::TextDisabled("#%u frame=%u %s", entry.sequence, entry.bakeFrame, ToGIBakeStateLabel(entry.state));
                    ImGui::SameLine();
                    UI::Text("[%s] %s", entry.phase, entry.message);
                }
                if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 4.0f) {
                    ImGui::SetScrollHereY(1.0f);
                }
                ImGui::EndChild();
            }
        }

        bool DrawMaterialEditor(const char* label, SurfaceMaterial& material)
        {
            bool changed = false;
            ImGui::PushID(label);
            UI::TextDisabled("%s", label);
            UI::Separator();
            int workflowIndex = static_cast<int>(material.workflow);
            if (UI::Combo("Workflow", &workflowIndex, "Metallic-Roughness\0Specular-Glossiness\0")) {
                if (workflowIndex < 0) {
                    workflowIndex = 0;
                } else if (workflowIndex > 1) {
                    workflowIndex = 1;
                }
                material.workflow = static_cast<MaterialWorkflow>(workflowIndex);
                changed = true;
            }

            if (material.workflow == MaterialWorkflow::SpecularGlossiness) {
                changed |= UI::Color4("Diffuse Color", material.baseColor);
                changed |= UI::Color3("Specular Color", material.specularColor);
                float glossiness = 1.0f - material.roughness;
                if (UI::Volume("Glossiness", &glossiness, 0.0f, 1.0f)) {
                    material.roughness = 1.0f - glossiness;
                    changed = true;
                }
            } else {
                changed |= UI::Color4("Base Color", material.baseColor);
                changed |= UI::Volume("Roughness", &material.roughness, 0.0f, 1.0f);
                changed |= UI::Volume("Metallic", &material.metallic, 0.0f, 1.0f);
            }
            changed |= UI::Color3("Emissive", material.emissive);
            changed |= UI::Volume("Reflection Strength", &material.reflectionStrength, 0.0f, 1.0f);
            changed |= UI::Volume("AO Strength", &material.occlusionStrength, 0.0f, 1.0f);
            changed |= UI::Volume("Transmission", &material.transmission, 0.0f, 1.0f);
            changed |= UI::Volume("IOR", &material.ior, 1.0f, 2.5f);
            if (material.baseColor[3] < 0.999f || material.transmission > 0.0f) {
                changed |= UI::Volume("Transparent Shell", &material.transparentShellStrength, 0.0f, 2.0f);
            }
            ImGui::PopID();
            return changed;
        }

        std::optional<bool> ParseBool(const std::string& text)
        {
            if (text == "0" || text == "off" || text == "false") {
                return false;
            }
            if (text == "1" || text == "on" || text == "true") {
                return true;
            }
            return std::nullopt;
        }

        // The gizmo toggle must be reachable from an automated verification script, since
        // comparing screenshots needs the exact same camera pose and nudging a panel by hand
        // shifts the camera. The gizmo state lives in the framework's DirectionalLightGizmo.
        //
        // The handler captures the ApplicationCore reference; ApplicationCore owns the command
        // registry, so the registry (and this lambda) never outlives it.
        void RegisterGizmoCommands(ApplicationCore& app)
        {
            Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
            if (!registry) {
                return;
            }

            registry->Register("light.gizmo",
                "<0|1> - show the directional light gizmo overlay (no argument: report current)",
                [&app](const std::vector<std::string>& args) -> std::string {
                    DirectionalLightGizmo& gizmo = Tools::GetDirectionalLightGizmo(app);
                    if (args.empty()) {
                        return std::string("OK lightGizmo=") + (gizmo.IsVisible() ? "1" : "0");
                    }
                    const std::optional<bool> value = ParseBool(args[0]);
                    if (!value) {
                        return "ERR usage: light.gizmo <0|1>";
                    }
                    gizmo.SetVisible(*value);
                    return std::string("OK lightGizmo=") + (gizmo.IsVisible() ? "1" : "0");
                });
        }
    }

    void RenderingApp::RegisterUI(ApplicationCore& app)
    {
        RegisterGizmoCommands(app);

        // One tab per registry entry (UIPanelRegistry), like FluidApp's "Fluid" window, so the
        // editor's Window menu lists the panel under "PBR" and the default layout docks it next to
        // Details. The tab bar is the registry's, not this file's.
        ImGuiCoordinator& ui = ImGuiCoordinator::Instance();
        ui.RegisterTab("PBR Controls", "PBR", "Rendering", [this, &app]() {
            DrawRenderingTab(app);
        });

        ui.RegisterTab("PBR Controls", "PBR", "Common", [this, &app]() {
            if (app.GetDeltaTime() > 0.0f) {
                UI::Text("FPS: %.1f", 1.0f / app.GetDeltaTime());
            } else {
                UI::Text("FPS: --");
            }
        });

        ui.RegisterTab("PBR Controls", "PBR", "GI", [this, &app]() {
            UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::GlobalIllumination),
                          app.RenderFeatureUnsupportedReason(RenderFeature::GlobalIllumination)};

            bool giEnabled = app.GetGIEnabled();
            if (UI::Checkbox("Enable GI", &giEnabled))
                app.SetGIEnabled(giEnabled);

            UI::Separator();
            UI::Text("Bake Status");

            if (!app.GetProbeGridInfo().initialized) {
                UI::TextDisabled("(GI not initialized — load a scene first)");
            } else {
                DrawGIBakeStatus(app.GetGIBakeStatus());

                if (app.IsGIBaked()) {
                    UI::TextColored({0.4f, 1.f, 0.4f, 1.f}, "GI data ready");
                } else if (!app.IsGIBaking()) {
                    UI::TextColored({1.f, 0.5f, 0.f, 1.f}, "No GI data. Press Bake to generate.");
                }

                bool giContinuous = app.GetGIContinuousMode();
                if (UI::Checkbox("Continuous update (DDGI)", &giContinuous))
                    app.SetGIContinuousMode(giContinuous);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Keep re-tracing probes forever instead of stopping after one full pass, so GI tracks moving lights/geometry.");

                if (UI::Button(app.IsGIBaked() ? "Rebuild GI" : "Bake GI")) {
                    app.ResetAndRebakeGI();
                }
                ImGui::SameLine();
                if (UI::Button("Cancel Bake")) {
                    app.CancelGIBake();
                }
            }

            UI::Separator();
            UI::Text("Settings");
            float intensity = app.GetGIIntensity();
            if (UI::Volume("GI Intensity", &intensity, 0.f, 5.f))
                app.SetGIIntensity(intensity);
            float ema = app.GetGIEmaAlpha();
            if (UI::Volume("EMA Alpha", &ema, 0.01f, 1.f))
                app.SetGIEmaAlpha(ema);

            UI::Separator();
            UI::Text("Probe Grid Debug");
            bool probeDebug = app.GetDebugProbeGridEnabled();
            if (UI::Checkbox("Show Probe Spheres", &probeDebug))
                app.SetDebugProbeGridEnabled(probeDebug);
            int probeGridPreset = m_probeGridPreset;
            if (UI::Combo("Grid Preset", &probeGridPreset, "Interior\0Wide\0Very Wide\0Scene Auto\0")) {
                m_probeGridPreset = probeGridPreset;
                ApplyProbeGridPreset(app, m_probeGridPreset);
            }
            if (probeDebug) {
                float probeRadius = app.GetDebugProbeRadius();
                if (UI::Volume("Probe Radius", &probeRadius, 0.05f, 2.f))
                    app.SetDebugProbeRadius(probeRadius);
            }
            const auto grid = app.GetProbeGridInfo();
            UI::TextDisabled("Grid: %ux%ux%u  Total: %u probes",
                             grid.countX, grid.countY, grid.countZ,
                             grid.totalProbeCount);
            UI::TextDisabled("Origin: (%.1f, %.1f, %.1f)  Spacing: %.2fm",
                             grid.originX, grid.originY, grid.originZ,
                             grid.spacingX);
            UI::TextDisabled("Probe memory: %.1f MB", grid.totalProbeCount * 144.0f / (1024.0f * 1024.0f));

            // Probe spacing is what sets the period of the interpolation banding visible on
            // large flat surfaces, so it is the knob for that artefact. Applying it rebuilds
            // the grid and rebakes, which is why it is a button rather than a live slider.
            static float s_targetSpacing = 0.0f;
            if (s_targetSpacing <= 0.0f) {
                s_targetSpacing = grid.spacingX;
            }
            UI::Volume("Target Spacing (m)", &s_targetSpacing, 0.25f, 4.0f);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Probe count grows with 1/spacing^3 -- halving the spacing is 8x the probes\n"
                                  "and 8x the bake time. The budget below caps it.");
            }
            static int s_probeBudget = 16384;
            UI::IntVolume("Probe Budget", &s_probeBudget, 4096, 262144);
            if (UI::Button("Apply Spacing (rebake)")) {
                const float applied = app.SetProbeGridSpacing(s_targetSpacing, static_cast<std::uint32_t>(s_probeBudget));
                // The budget can coarsen the request; show what actually took effect.
                s_targetSpacing = applied;
            }
        });

        ui.RegisterTab("PBR Controls", "PBR", "Particle", [this, &app]() {
            UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::Particles),
                          app.RenderFeatureUnsupportedReason(RenderFeature::Particles)};
            UI::Text("Particles (V1)");
            bool particlesEnabled = app.GetParticlesEnabled();
            if (UI::Checkbox("Show Particles", &particlesEnabled)) app.SetParticlesEnabled(particlesEnabled);
            if (particlesEnabled) {
                float emissionRate = app.GetParticleEmissionRate();
                if (UI::Volume("Emission Rate", &emissionRate, 0.0f, 1000.0f)) app.SetParticleEmissionRate(emissionRate);
                float gravity = app.GetParticleGravity();
                if (UI::Volume("Gravity", &gravity, -20.0f, 0.0f)) app.SetParticleGravity(gravity);
                float drag = app.GetParticleDrag();
                if (UI::Volume("Drag", &drag, 0.0f, 2.0f)) app.SetParticleDrag(drag);
            }
        });

        ui.RegisterTab("PBR Controls", "PBR", "Primitives", [this, &app]() {
            UI::TextDisabled("External model assets are not required for this scene.");

            bool changed = false;
            if (m_sphereModel) {
                changed |= DrawMaterialEditor("Sphere", m_sphereMaterial);
            }
            if (m_boxModel) {
                changed |= DrawMaterialEditor("Box", m_boxMaterial);
            }
            if (m_transparentSphereModel) {
                changed |= DrawMaterialEditor("Transparent Sphere", m_transparentSphereMaterial);
            }
            if (m_transparentBoxModel) {
                changed |= DrawMaterialEditor("Transparent Box", m_transparentBoxMaterial);
            }

            if (changed) {
                if (m_sphereModel) {
                    m_sphereModel->SetMaterial(0u, m_sphereMaterial);
                }
                if (m_boxModel) {
                    m_boxModel->SetMaterial(0u, m_boxMaterial);
                }
                if (m_transparentSphereModel) {
                    m_transparentSphereModel->SetMaterial(0u, m_transparentSphereMaterial);
                }
                if (m_transparentBoxModel) {
                    m_transparentBoxModel->SetMaterial(0u, m_transparentBoxMaterial);
                }
                app.InvalidateRenderObjects();
            }
        });
    }
}
