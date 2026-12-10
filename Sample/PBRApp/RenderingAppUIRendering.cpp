// The "Rendering" tab was the largest single tab body in RegisterUI's ImGui panel, so it was
// split out of RenderingAppUI.cpp into this file to keep every UI file under the
// single-responsibility line-count threshold. RenderingAppUI.cpp still owns the UI::Tab that
// invokes DrawRenderingTab, so the tab order stays readable from one place. The render-pass
// builder helpers below are only used by this tab, so they moved along with it.

#include "RenderingApp.h"
#include "ApplicationCore.h"
#include "UI/UIButton.h"
#include "UI/UIGate.h"
#include "UI/UIIntVolume.h"
#include "UI/UILayout.h"
#include "UI/UIText.h"
#include "UI/UIVolume.h"
#include "imgui.h"

#include <algorithm>
#include <array>
#include <string>
#include <vector>
#include "Application/UI/UIParts.h"
#include "Application/RenderTypes/Graphics.h"

namespace SasamiEngine::Sample::PBR
{
    namespace
    {
        struct RenderPassBuilderUIEntry
        {
            const char* label = "";
            RendererEnums::RenderPassType type = RendererEnums::RenderPassType::OpaqueGBuffer;
            // Shown but not toggleable: deferred lighting reads this pass's targets, so
            // dropping it renders from targets nothing wrote. Renderer::SetRenderPassSequence
            // restores it regardless; listing it here keeps the UI honest about the graph.
            bool required = false;
            RenderFeature feature = RenderFeature::RenderGraph;
        };

        // Every RenderPassType a sequence can hold. Passes inserted by tag (Fxaa, VolumetricFog, ...)
        // are not sequence entries; they are listed read-only below from Renderer::GetRenderPassTags.
        constexpr std::array<RenderPassBuilderUIEntry, 17> kRenderPassBuilderUIEntries = {{
            { "Shadow", RendererEnums::RenderPassType::Shadow, false, RenderFeature::RenderGraph },
            { "Opaque GBuffer", RendererEnums::RenderPassType::OpaqueGBuffer, true, RenderFeature::RenderGraph },
            { "Runtime AO", RendererEnums::RenderPassType::RuntimeAO, false, RenderFeature::AmbientOcclusion },
            { "Runtime AO Blur", RendererEnums::RenderPassType::RuntimeAOBlur, false, RenderFeature::AmbientOcclusion },
            { "Lighting", RendererEnums::RenderPassType::Lighting, false, RenderFeature::RenderGraph },
            { "Toon Outline", RendererEnums::RenderPassType::ToonOutline, false, RenderFeature::RenderGraph },
            { "Screen Space Reflection", RendererEnums::RenderPassType::ScreenSpaceReflection, false, RenderFeature::ScreenSpaceReflections },
            { "Screen Space Reflection Composite", RendererEnums::RenderPassType::ScreenSpaceReflectionComposite, false, RenderFeature::ScreenSpaceReflections },
            { "Software Reflection", RendererEnums::RenderPassType::SoftwareReflection, false, RenderFeature::SoftwareRayTracing },
            { "Software Reflection Composite", RendererEnums::RenderPassType::SoftwareReflectionComposite, false, RenderFeature::SoftwareRayTracing },
            { "Skybox", RendererEnums::RenderPassType::Skybox, false, RenderFeature::RenderGraph },
            { "Procedural Sky", RendererEnums::RenderPassType::ProceduralSky, false, RenderFeature::RenderGraph },
            { "Transparent Backface Distance", RendererEnums::RenderPassType::TransparentBackfaceDistance, false, RenderFeature::RenderGraph },
            { "Transparent Scene Color Copy", RendererEnums::RenderPassType::TransparentSceneColorCopy, false, RenderFeature::RenderGraph },
            { "Transparent Lighting", RendererEnums::RenderPassType::TransparentLighting, false, RenderFeature::RenderGraph },
            { "Transparent Composite", RendererEnums::RenderPassType::TransparentComposite, false, RenderFeature::RenderGraph },
            { "Post Process", RendererEnums::RenderPassType::PostProcess, false, RenderFeature::PostProcess },
        }};

        bool HasRenderPass(const std::vector<ApplicationCore::RenderPassType>& sequence,
                           RendererEnums::RenderPassType type)
        {
            return std::find(sequence.begin(), sequence.end(), type) != sequence.end();
        }

        void DrawRenderPassBuilderControls(ApplicationCore& app)
        {
            if (!UI::CollapsingHeader("Render Node Preset", ImGuiTreeNodeFlags_DefaultOpen)) {
                return;
            }


            std::vector<ApplicationCore::RenderPassType> currentSequence = app.GetRenderPassSequence();
            std::vector<ApplicationCore::RenderPassType> nextSequence;
            nextSequence.reserve(kRenderPassBuilderUIEntries.size());
            bool changed = false;

            for (const RenderPassBuilderUIEntry& entry : kRenderPassBuilderUIEntries) {
                bool enabled = HasRenderPass(currentSequence, entry.type);
                if (entry.required) {
                    bool alwaysOn = true;
                    {
                        UI::Gate gate{app.IsRenderFeatureSupported(entry.feature), app.RenderFeatureUnsupportedReason(entry.feature)};
                        ImGui::BeginDisabled();
                        UI::Checkbox(entry.label, &alwaysOn);
                        ImGui::EndDisabled();
                    }
                    ImGui::SameLine();
                    UI::TextDisabled("(required by deferred lighting)");
                    nextSequence.push_back(entry.type);
                    continue;
                }
                {
                    UI::Gate gate{app.IsRenderFeatureSupported(entry.feature), app.RenderFeatureUnsupportedReason(entry.feature)};
                    if (UI::Checkbox(entry.label, &enabled)) {
                        changed = true;
                    }
                }
                if (enabled) {
                    nextSequence.push_back(entry.type);
                }
            }

            if (UI::Button("Reset Passes")) {
                app.UseDefaultRenderNodePreset();
                return;
            }

            if (changed && !nextSequence.empty()) {
                app.SetRenderPassSequence(nextSequence);
            }

            // Read-only: includes the passes inserted by tag, which the checkboxes above cannot hold.
            if (UI::TreeNode("Passes in graph")) {
                const std::vector<std::string> tags = app.GetRenderPassTags();
                UI::TextDisabled("%zu passes, execution order", tags.size());
                for (const std::string& tag : tags) {
                    UI::TextDisabled("%s", tag.c_str());
                }
                UI::TreePop();
            }
        }
    }

    void RenderingApp::DrawRenderingTab(ApplicationCore& app)
    {

        int renderPathMode = app.GetRenderPathModeIndex();
        const bool hardwareRtSelected =
            (renderPathMode == static_cast<int>(RendererEnums::RenderPathMode::HardwareRayTracing));
        const char* renderTypePreview = hardwareRtSelected ? "Hardware RT" : "Raster";
        if (ImGui::BeginCombo("Render Type", renderTypePreview)) {
            if (UI::Selectable("Raster", !hardwareRtSelected)) {
                renderPathMode = static_cast<int>(RendererEnums::RenderPathMode::Raster);
                app.SetRenderPathModeIndex(renderPathMode);
            }
            {
                UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::HardwareRayTracing),
                              app.RenderFeatureUnsupportedReason(RenderFeature::HardwareRayTracing)};
                if (UI::Selectable("Hardware RT", hardwareRtSelected)) {
                    renderPathMode = static_cast<int>(RendererEnums::RenderPathMode::HardwareRayTracing);
                    app.SetRenderPathModeIndex(renderPathMode);
                }
            }
            ImGui::EndCombo();
        }
        const bool isRasterRenderType =
            (renderPathMode == static_cast<int>(RendererEnums::RenderPathMode::Raster));
        const bool isRayTracingRenderType =
            (renderPathMode == static_cast<int>(RendererEnums::RenderPathMode::HardwareRayTracing));

        UI::Separator();
        if (isRasterRenderType) {
            DrawRenderPassBuilderControls(app);
            UI::Separator();
        }
        if (isRasterRenderType) {
            // --- Geometry pipeline comparison ---
            bool useMeshShader   = app.GetUseMeshShader();
            bool useTessellation = app.GetUseTessellation();

            UI::TextDisabled("Geometry Pipeline");
            // Two independent axes, not one mode list. Virtual geometry replaces the CPU-issued
            // per-item draw of static opaque meshes with GPU cluster selection; the tessellation
            // toggle below picks which pipeline the remaining vertex-shader draws use (skinned
            // meshes, and static opaque too whenever virtual geometry is off).
            {
                UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::VirtualGeometry),
                              app.RenderFeatureUnsupportedReason(RenderFeature::VirtualGeometry)};
                if (UI::Checkbox("Virtual geometry (AS/MS clusters)", &useMeshShader)) {
                    app.SetUseMeshShader(useMeshShader);
                }
                ImGui::SameLine();
                UI::TextDisabled("(?)");
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("GPU-driven cluster path for static opaque geometry.\n"
                                      "Falls back to the vertex-shader path automatically when the\n"
                                      "hardware has no mesh shader support.");
                }
                if (useMeshShader) {
                    UI::TextDisabled("Cluster LOD threshold: render.lodthreshold <px> (CLI)");
                }
            }

            {
                UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::Tessellation),
                              app.RenderFeatureUnsupportedReason(RenderFeature::Tessellation)};
                UI::TextDisabled("Vertex shader path");
                if (UI::RadioButton("Standard (VS only)", !useTessellation)) {
                    app.SetUseTessellation(false);
                }
                if (UI::RadioButton("Tessellation (VS+HS+DS+GS)", useTessellation)) {
                    app.SetUseTessellation(true);
                }

                // Debug options that are only relevant for specific pipeline modes
                if (useTessellation) {
                    bool tessWireframe = app.GetTessWireframeEnabled();
                    if (UI::Checkbox("Tessellation Wireframe", &tessWireframe)) {
                        app.SetTessWireframeEnabled(tessWireframe);
                    }
                    ImGui::SameLine();
                    UI::TextDisabled("(?)");
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Render tessellated polygons as wireframe\nto visualize the geometry formed by the tessellation stage.");
                    }
                    bool tessDebug = app.GetTessDebugColorsEnabled();
                    if (UI::Checkbox("Tessellation Patch Colors", &tessDebug)) {
                        app.SetTessDebugColorsEnabled(tessDebug);
                    }
                    ImGui::SameLine();
                    UI::TextDisabled("(?)");
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Flat-shade each tessellation patch with a unique\nhash-based color to visualize patch boundaries.");
                    }
                }
            }

            int debugMode = app.GetGBufferDebugViewIndex();
            if (UI::Combo("GBuffer Debug", &debugMode,
                             "Final Lit\0Albedo\0Normal\0Roughness\0Metallic\0Ambient Occlusion\0Shadow\0Emissive\0Runtime AO Raw\0Runtime AO Filtered\0Directional Light Dir\0Directional NdotL\0Reflection Radiance\0Reflection Alpha\0SWRT Reflection Hit Distance\0SWRT Reflection Composite\0Shadow Cascade Index\0Indirect Diffuse (GI)\0Indirect Specular\0Direct Lighting\0Indirect Irradiance (no albedo)\0Indirect Total (Diffuse + Specular)\0Specular Workflow (F0)\0Shading Model\0")) {
                app.SetGBufferDebugViewIndex(debugMode);
            }

            UI::TextDisabled("Shortcut: F2 (cycle)");

            bool softwareDirectionalShadow = app.GetRasterSoftwareRayTracedDirectionalShadowEnabled();
            {
                UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::SoftwareRayTracing),
                              app.RenderFeatureUnsupportedReason(RenderFeature::SoftwareRayTracing)};
                if (UI::Checkbox("SWRT Directional Shadow", &softwareDirectionalShadow)) {
                    app.SetRasterSoftwareRayTracedDirectionalShadowEnabled(softwareDirectionalShadow);
                }
            }
            // GI / SSR / SWRT / HWRT are one exclusive choice (task 20260903-todo113). HWRT is
            // greyed out with the reason when the device has no DXR.
            {
                using Method = RendererEnums::IndirectLightingMethod;

                struct MethodOption { Method value; const char* label; };
                static const MethodOption kOptions[] = {
                    { Method::ProbeGI,                     "GI Probes (diffuse)" },
                    { Method::ScreenSpaceReflection,       "Screen Space Reflections (SSR)" },
                    { Method::SoftwareRayTracedReflection, "Software RT Reflections (SWRT)" },
                    { Method::HardwareRayTracing,          "Hardware RT (HWRT, whole pipeline)" },
                };
                const Method current = app.GetIndirectLightingMethod();
                const char* currentLabel = "None";
                for (const MethodOption& o : kOptions) {
                    if (o.value == current) { currentLabel = o.label; }
                }
                if (ImGui::BeginCombo("Indirect Lighting", currentLabel)) {
                    for (const MethodOption& o : kOptions) {
                        const bool unavailable = o.value == Method::HardwareRayTracing &&
                                                 !app.IsHardwareRayTracingSupported();
                        ImGui::BeginDisabled(unavailable);
                        if (UI::Selectable(o.label, o.value == current)) {
                            app.SetIndirectLightingMethod(o.value);
                        }
                        ImGui::EndDisabled();
                        if (unavailable && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                            ImGui::SetTooltip("This device / backend has no DXR support.");
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SetItemTooltip("Exactly one of the four at a time (GI by default).\nGI probes give indirect diffuse only; a reflection method turns them off,\nso the diffuse falls back to IBL / sky ambient.\nHWRT switches the whole pipeline to DXR (same as Render Path).");
            }
            const RendererEnums::IndirectLightingMethod indirectMethod =
                app.GetIndirectLightingMethod();
            const bool screenSpaceReflections =
                indirectMethod == RendererEnums::IndirectLightingMethod::ScreenSpaceReflection;
            const bool softwareReflections =
                indirectMethod == RendererEnums::IndirectLightingMethod::SoftwareRayTracedReflection;
            if (screenSpaceReflections) {
                UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::ScreenSpaceReflections),
                              app.RenderFeatureUnsupportedReason(RenderFeature::ScreenSpaceReflections)};
                float ssrMaxDistance = app.GetSSRMaxDistance();
                if (UI::Volume("SSR Max Distance", &ssrMaxDistance, 1.0f, 100.0f))
                    app.SetSSRMaxDistance(ssrMaxDistance);
                float ssrThickness = app.GetSSRThickness();
                if (UI::Volume("SSR Thickness", &ssrThickness, 0.01f, 2.0f))
                    app.SetSSRThickness(ssrThickness);
                float ssrStepCount = app.GetSSRStepCount();
                if (UI::Volume("SSR Step Count", &ssrStepCount, 8.0f, 128.0f))
                    app.SetSSRStepCount(ssrStepCount);
                float ssrRoughnessCutoff = app.GetSSRRoughnessCutoff();
                if (UI::Volume("SSR Roughness Cutoff", &ssrRoughnessCutoff, 0.0f, 1.0f))
                    app.SetSSRRoughnessCutoff(ssrRoughnessCutoff);
                float ssrRefineSteps = app.GetSSRRefineSteps();
                if (UI::Volume("SSR Refine Steps", &ssrRefineSteps, 0.0f, 8.0f))
                    app.SetSSRRefineSteps(ssrRefineSteps);
                float ssrEdgeFade = app.GetSSREdgeFade();
                if (UI::Volume("SSR Edge Fade", &ssrEdgeFade, 0.0f, 0.5f))
                    app.SetSSREdgeFade(ssrEdgeFade);
                float ssrNormalOffset = app.GetSSRNormalOffset();
                if (UI::Volume("SSR Normal Offset", &ssrNormalOffset, 0.0f, 0.5f))
                    app.SetSSRNormalOffset(ssrNormalOffset);
                float ssrIntensity = app.GetSSRIntensity();
                if (UI::Volume("SSR Intensity", &ssrIntensity, 0.0f, 2.0f))
                    app.SetSSRIntensity(ssrIntensity);
            }
            bool aoUsesRtao = false;
            {
                UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::AmbientOcclusion),
                              app.RenderFeatureUnsupportedReason(RenderFeature::AmbientOcclusion)};
                int aoMode = app.GetAmbientOcclusionModeIndex();
                if (UI::Combo("AO Mode", &aoMode, "Material Only\0Runtime AO Only\0RTAO Only\0Hybrid (Material * Runtime AO)\0")) {
                    app.SetAmbientOcclusionModeIndex(aoMode);
                }
                const bool aoUsesRuntimeAo = (aoMode != 0);
                int runtimeAoMethod = app.GetRuntimeAOMethodIndex();
                const bool forceRtaoOnly = (aoMode == 2);
                if (aoUsesRuntimeAo && !forceRtaoOnly) {
                    if (UI::Combo("Runtime AO Method", &runtimeAoMethod, "SSAO\0RTAO\0GTAO\0CORTAO\0")) {
                        app.SetRuntimeAOMethodIndex(runtimeAoMethod);
                    }
                }
                aoUsesRtao = aoUsesRuntimeAo && (forceRtaoOnly || runtimeAoMethod == 1);
                const bool aoUsesSsao = aoUsesRuntimeAo && !aoUsesRtao;
                // GTAO and CORTAO ignore bias and thickness (Docs/Notes/ao-contact-shadow.md), so their sliders are hidden.
                const bool aoUsesGtao = aoUsesSsao && (runtimeAoMethod == 2 || runtimeAoMethod == 3);
                if (aoUsesRuntimeAo) {
                    float runtimeAoRadius = app.GetRuntimeAORadius();
                    if (UI::Volume("Runtime AO Radius",
                                   &runtimeAoRadius,
                                   0.05f,
                                   3.0f)) {
                        app.SetRuntimeAORadius(runtimeAoRadius);
                    }
                    float runtimeAoBias = app.GetRuntimeAOBias();
                    if (!aoUsesGtao && UI::Volume("Runtime AO Bias",
                                                  &runtimeAoBias,
                                                  0.001f,
                                                  0.1f)) {
                        app.SetRuntimeAOBias(runtimeAoBias);
                    }
                    float runtimeAoIntensity = app.GetRuntimeAOIntensity();
                    // RTAO and GTAO raise visibility to this power; SSAO scales its occlusion by it.
                    const bool aoIntensityIsPower = aoUsesRtao || aoUsesGtao;
                    if (UI::Volume(aoIntensityIsPower ? "Runtime AO Power" : "Runtime AO Intensity",
                                   &runtimeAoIntensity,
                                   0.0f,
                                   4.0f)) {
                        app.SetRuntimeAOIntensity(runtimeAoIntensity);
                    }
                    float skyAmbient = app.GetSkyAmbientIntensity();
                    if (UI::Volume("Sky Ambient", &skyAmbient, 0.0f, 4.0f, "%.2f")) {
                        app.SetSkyAmbientIntensity(skyAmbient);
                    }
                    ImGui::SetItemTooltip("Diffuse light from the sky (environment SH, else a sky/ground hemisphere), scaled by AO. Used while GI is off and IBL is 0; 0 = none.");
                    float aoMinOcc = app.GetAoMinOcclusion();
                    if (UI::Volume("AO Min Occlusion", &aoMinOcc, 0.0f, 1.0f,
                                   "%.2f")) {
                        app.SetAoMinOcclusion(aoMinOcc);
                    }
                    ImGui::SetItemTooltip("Minimum brightness in fully-occluded areas (0=full black, UE-style floor).");
                    float aoDirectStrength = app.GetAoDirectLightingStrength();
                    if (UI::Volume("AO Direct Lighting", &aoDirectStrength, 0.0f, 1.0f,
                                   "%.2f")) {
                        app.SetAoDirectLightingStrength(aoDirectStrength);
                    }
                    ImGui::SetItemTooltip("How much AO darkens direct lighting (non-physical, fakes occlusion for unshadowed point/spot lights).");
                    float runtimeAoThickness = app.GetRuntimeAOThickness();
                    if (!aoUsesGtao && UI::Volume("Runtime AO Thickness",
                                                  &runtimeAoThickness,
                                                  0.01f,
                                                  0.75f)) {
                        app.SetRuntimeAOThickness(runtimeAoThickness);
                    }
                    if (aoUsesSsao) {
                        int ssaoQuality = app.GetRuntimeAOQualityIndex();
                        if (UI::Combo("SSAO Quality", &ssaoQuality, "Low\0Medium\0High\0")) {
                            app.SetRuntimeAOQualityIndex(ssaoQuality);
                        }
                        // Stability options (2026-10-30, far-field AO boiled when the camera moved). The first
                        // entry of each combo is the old behaviour.
                        Application::Graphics::SsaoStabilitySettings stability = app.GetSsaoStability();
                        bool stabilityChanged = false;
                        int noise = static_cast<int>(stability.noise);
                        if (UI::Combo("SSAO Noise", &noise, "White hash (old)\0Tiled 4x4\0Interleaved gradient\0")) {
                            stability.noise = static_cast<Application::Graphics::SsaoNoiseMode>(noise);
                            stabilityChanged = true;
                        }
                        ImGui::SetItemTooltip("Per-pixel kernel rotation. Tiled 4x4 pairs with the 4x4 box blur.");
                        int blur = static_cast<int>(stability.blur);
                        if (UI::Combo("SSAO Blur", &blur, "5x5 NDC depth (old)\0005x5 linear depth\0004x4 box linear depth\0")) {
                            stability.blur = static_cast<Application::Graphics::SsaoBlurMode>(blur);
                            stabilityChanged = true;
                        }
                        if (stability.blur != Application::Graphics::SsaoBlurMode::NdcGaussian5) {
                            stabilityChanged |= UI::Volume("SSAO Blur Depth Tol", &stability.blurDepthTolerance, 0.002f, 0.2f, "%.3f");
                        }
                        stabilityChanged |= UI::Volume("SSAO Min Radius (px)", &stability.minRadiusPixels, 0.0f, 32.0f, "%.1f");
                        ImGui::SetItemTooltip("0 = off. Far away the world radius shrinks to a few pixels; this keeps it wider.");
                        stabilityChanged |= UI::Checkbox("SSAO Temporal", &stability.temporal);
                        if (stability.temporal) {
                            stabilityChanged |= UI::Volume("SSAO Temporal Alpha", &stability.temporalAlpha, 0.02f, 1.0f, "%.2f");
                            stabilityChanged |= UI::Volume("SSAO Temporal Depth Tol", &stability.temporalDepthTolerance, 0.005f, 0.3f, "%.3f");
                            stabilityChanged |= UI::Checkbox("SSAO Temporal Clamp", &stability.temporalClamp);
                        }
                        if (UI::Button("SSAO Stable Preset")) {
                            stability.noise = Application::Graphics::SsaoNoiseMode::Tiled4x4;
                            stability.blur = Application::Graphics::SsaoBlurMode::LinearBox4;
                            stability.minRadiusPixels = 6.0f;
                            stability.temporal = true;
                            stabilityChanged = true;
                        }
                        ImGui::SameLine();
                        if (UI::Button("SSAO Old")) {
                            stability = Application::Graphics::SsaoStabilitySettings{};
                            stabilityChanged = true;
                        }
                        if (stabilityChanged) {
                            app.SetSsaoStability(stability);
                        }
                    }
                    if (aoUsesRtao) {
                        const int aoSampleOptions[] = { 4, 8, 12, 16, 24, 32 };
                        int aoSampleIndex = 3;
                        int currentAoSamples = app.GetSwrtAoSampleCount();
                        for (int optionIndex = 0; optionIndex < 6; ++optionIndex) {
                            if (aoSampleOptions[optionIndex] == currentAoSamples) {
                                aoSampleIndex = optionIndex;
                                break;
                            }
                        }
                        if (UI::Combo("RTAO Samples",
                                         &aoSampleIndex,
                                         "4\0""8\0""12\0""16\0""24\0""32\0")) {
                            app.SetSwrtAoSampleCount(aoSampleOptions[aoSampleIndex]);
                        }
                    }
                }
            }
            if (softwareReflections) {
                UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::SoftwareRayTracing),
                              app.RenderFeatureUnsupportedReason(RenderFeature::SoftwareRayTracing)};
                int swrtMode = app.GetSwrtUseReSTIR() ? 1 : 0;
                if (UI::Combo("SWRT Mode", &swrtMode, "Standard (NEE)\0ReSTIR DI + SVGF\0")) {
                    app.SetSwrtUseReSTIR(swrtMode == 1);
                }
                if (!app.GetSwrtUseReSTIR()) {
                    int samplingMode = app.GetSwrtSamplingMode();
                    if (UI::Combo("SWRT Sampling", &samplingMode,
                                     "IS Only\0NEE Only\0MIS (IS + NEE)\0")) {
                        app.SetSwrtSamplingMode(samplingMode);
                    }
                    const int sppValues[] = { 1, 2, 4, 8 };
                    int sppIdx = 0;
                    int curSpp = app.GetSwrtSamplesPerPixel();
                    for (int i = 0; i < 4; ++i) { if (sppValues[i] == curSpp) { sppIdx = i; break; } }
                    if (UI::Combo("SWRT Sample/Pixel", &sppIdx, "1 (mirror)\0""2 samples\0""4 samples\0""8 samples\0")) {
                        app.SetSwrtSamplesPerPixel(sppValues[sppIdx]);
                    }
                    const int bounceValues[] = { 1, 2, 3, 4, 8 };
                    int bounceIdx = 1;
                    int curBounces = app.GetSwrtMaxBounces();
                    for (int i = 0; i < 5; ++i) { if (bounceValues[i] == curBounces) { bounceIdx = i; break; } }
                    if (UI::Combo("SWRT Max Bounces", &bounceIdx, "1 bounce\0""2 bounces\0""3 bounces\0""4 bounces\0""8 bounces\0")) {
                        app.SetSwrtMaxBounces(bounceValues[bounceIdx]);
                    }
                    bool denoiserEnabled = app.GetSwrtDenoiserEnabled();
                    if (UI::Checkbox("SWRT Denoiser", &denoiserEnabled)) {
                        app.SetSwrtDenoiserEnabled(denoiserEnabled);
                    }
                    int atrousIterations = app.GetSwrtReflectionAtrousIterations();
                    if (UI::IntVolume("SWRT A-Trous Iterations", &atrousIterations, 0, 5)) {
                        app.SetSwrtReflectionAtrousIterations(atrousIterations);
                    }
                }
                if (softwareDirectionalShadow || softwareReflections || aoUsesRtao) {
                    {
                        UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::SoftwareRayTracing),
                                      app.RenderFeatureUnsupportedReason(RenderFeature::SoftwareRayTracing)};
                        int rayTracingPreset = app.GetRayTracingPerformancePresetIndex();
                        if (UI::Combo("SWRT Partial RT Preset", &rayTracingPreset, "Balanced\0Performance\0Ultra Fast\0")) {
                            app.SetRayTracingPerformancePresetIndex(rayTracingPreset);
                        }
                    }

                    const auto rayTracingStats = app.GetRayTracingStats();
                    UI::TextDisabled("SWRT Partial RT: %ux%u",
                                     rayTracingStats.renderWidth,
                                     rayTracingStats.renderHeight);
                    UI::TextDisabled("SWRT Partial RT Cost: total %.2f ms / build %.2f / trace %.2f / copy %.2f",
                                     rayTracingStats.lastFrameMs,
                                     rayTracingStats.sceneBuildMs,
                                     rayTracingStats.traceMs,
                                     rayTracingStats.copyMs);
                    UI::TextDisabled("SWRT Scene: %u instances / %u triangles / %u BVH nodes",
                                     rayTracingStats.instanceCount,
                                     rayTracingStats.triangleCount,
                                     rayTracingStats.bvhNodeCount);
                    UI::TextDisabled("SWRT Shadow: %s / cache %s / %ux%u / interval %u",
                                     rayTracingStats.shadowUpdatedThisFrame ? "updated" : "idle",
                                     rayTracingStats.shadowReusedThisFrame ? "reuse" : "fresh",
                                     rayTracingStats.shadowMapSize,
                                     rayTracingStats.shadowMapSize,
                                     rayTracingStats.shadowUpdateInterval);
                    UI::TextDisabled("SWRT Reflection: %s / cache %s / %ux%u / interval %u / phase %u/%u",
                                     rayTracingStats.reflectionUpdatedThisFrame ? "updated" : "idle",
                                     rayTracingStats.reflectionReusedThisFrame ? "reuse" : "fresh",
                                     rayTracingStats.reflectionWidth,
                                     rayTracingStats.reflectionHeight,
                                     rayTracingStats.reflectionUpdateInterval,
                                     rayTracingStats.reflectionPhaseCount > 0u ? (rayTracingStats.reflectionPhaseIndex + 1u) : 0u,
                                     rayTracingStats.reflectionPhaseCount);
                    UI::TextDisabled("SWRT Reflection Filter: roughness <= %.2f / energy >= %.2f / distance <= %.1f",
                                     rayTracingStats.reflectionMaxRoughness,
                                     rayTracingStats.reflectionMinEnergy,
                                     rayTracingStats.reflectionMaxDistance);
                }
            }

            UI::Separator();
            if (isRayTracingRenderType) {
                {
                    UI::Gate gate{app.IsRenderFeatureSupported(RenderFeature::HardwareRayTracing),
                                  app.RenderFeatureUnsupportedReason(RenderFeature::HardwareRayTracing)};
                    int rayTracingPreset = app.GetRayTracingPerformancePresetIndex();
                    if (UI::Combo("RT Preset", &rayTracingPreset, "Balanced\0Performance\0Ultra Fast\0")) {
                        app.SetRayTracingPerformancePresetIndex(rayTracingPreset);
                    }
                    int rayTracingBounceCount = app.GetRayTracingMaxBounceCount();
                    if (UI::IntVolume("RT Bounce Count", &rayTracingBounceCount, 1, 8)) {
                        app.SetRayTracingMaxBounceCount(rayTracingBounceCount);
                    }
                    UI::TextDisabled("1 = primary only, default = 2");
                    bool dynamicResolutionEnabled = app.GetRayTracingDynamicResolutionEnabled();
                    if (UI::Checkbox("RT Dynamic Resolution", &dynamicResolutionEnabled)) {
                        app.SetRayTracingDynamicResolutionEnabled(dynamicResolutionEnabled);
                    }
                }

                const auto rayTracingStats = app.GetRayTracingStats();
                UI::TextDisabled("HWRT Support: %s", app.IsHardwareRayTracingSupported() ? "Yes" : "No");
                UI::TextDisabled("RT Backend: %s",
                                 rayTracingStats.usingHardwarePath ? "Hardware"
                                 : "Unavailable");
                UI::TextDisabled("RT Scene: %u instances / %u triangles",
                                 rayTracingStats.instanceCount,
                                 rayTracingStats.triangleCount);
                UI::TextDisabled("RT BVH Nodes: %u", rayTracingStats.bvhNodeCount);
                UI::TextDisabled("RT Internal: %ux%u (%.2fx)",
                                 rayTracingStats.renderWidth,
                                 rayTracingStats.renderHeight,
                                 rayTracingStats.dynamicResolutionScale);
                UI::TextDisabled("RT Quality: %s",
                                 (rayTracingStats.qualityTier == 0u) ? "Full"
                                 : (rayTracingStats.qualityTier == 1u) ? "Fast"
                                 : "UltraFast");
                UI::TextDisabled("RT Cost: total %.2f ms / build %.2f / trace %.2f / copy %.2f",
                                 rayTracingStats.lastFrameMs,
                                 rayTracingStats.sceneBuildMs,
                                 rayTracingStats.traceMs,
                                 rayTracingStats.copyMs);
                UI::TextDisabled("RT Detail: primary %.2f / shadow %.2f / shade %.2f / resolve %.2f",
                                 rayTracingStats.primaryTraceMs,
                                 rayTracingStats.shadowTraceMs,
                                 rayTracingStats.shadeMs,
                                 rayTracingStats.resolveMs);
            }

            UI::TextDisabled("Mesh Shader Path: optional DX12 Ultimate path");
        }
    }
}
