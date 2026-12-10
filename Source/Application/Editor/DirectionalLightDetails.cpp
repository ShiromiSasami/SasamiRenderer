#include "Application/Editor/DirectionalLightDetails.h"
#include "Application/Tools/AppTools.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Editor/DirectionalLightGizmo.h"
#include "Application/Light/DirectionalLight.h"
#include "Application/UI/UIAngle.h"
#include "Application/UI/UIColor.h"
#include "Application/UI/UICommitPolicy.h"
#include "Application/UI/UIVolume.h"
#include "Renderer/Runtime/Renderer.h"
#include "imgui.h"

#include <cstdint>
#include <cstdio>
#include "Application/UI/UIParts.h"

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        void Tooltip(const char* text)
        {
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("%s", text);
            }
        }

        // Light and shadow values of DirectionalLight. Returns true when one changed.
        bool DrawLightValues(ApplicationCore& app, DirectionalLight& light)
        {
            bool changed = false;
            UI::SeparatorText("Light");
            changed |= UI::Angle("Yaw", &light.yaw, -180.0f, 180.0f);
            // DirectionFromYawPitch is injective only over +-89 deg; past it the sun swings back down.
            changed |= UI::Angle("Pitch", &light.pitch, -89.0f, 89.0f);
            changed |= UI::Color4("Color", light.color.Data());
            changed |= UI::Volume("Intensity", &light.intensity, 0.0f, 10.0f);

            UI::SeparatorText("Shadow");
            int shadowMode = static_cast<int>(light.shadowMode);
            changed |= UI::RadioButton("Single", &shadowMode, static_cast<int>(DirectionalShadowMode::Single));
            ImGui::SameLine();
            changed |= UI::RadioButton("CSM4", &shadowMode, static_cast<int>(DirectionalShadowMode::Csm4));
            ImGui::SameLine();
            changed |= UI::RadioButton("VSM", &shadowMode, static_cast<int>(DirectionalShadowMode::Vsm));
            ImGui::SameLine();
            changed |= UI::RadioButton("VSM4", &shadowMode, static_cast<int>(DirectionalShadowMode::Vsm4));
            light.shadowMode = static_cast<DirectionalShadowMode>(shadowMode);
            if (shadowMode >= static_cast<int>(DirectionalShadowMode::Vsm))
            {
                bool vsmBlur = app.GetVsmBlurEnabled();
                if (UI::Checkbox("VSM blur", &vsmBlur))
                {
                    app.SetVsmBlurEnabled(vsmBlur);
                }
                changed |= UI::Checkbox("Layered VSM", &light.vsmLayered);
            }
            changed |= UI::Checkbox("Contact shadows", &light.contactShadowEnabled);
            changed |= UI::Volume("Shadow distance", &light.shadowDistance, 5.0f, 250.0f);

            if (ImGui::TreeNode("Projection"))
            {
                changed |= UI::Volume("Distance", &light.distance, 0.1f, 50.0f);
                Tooltip("Shadow camera distance from the scene centre.\nNot a physical light falloff.");
                changed |= UI::Volume("Ortho half", &light.orthoHalf, 0.1f, 50.0f);
                Tooltip("Half size of the single-map orthographic projection.\nLarger covers more, with fewer texels per metre.");
                changed |= UI::Volume("Near", &light.nearZ, 0.01f, 100.0f);
                changed |= UI::Volume("Far", &light.farZ, 0.02f, 300.0f);
                ImGui::TreePop();
            }
            if (ImGui::TreeNode("Cascades and bias"))
            {
                changed |= UI::Volume("Cascade exponent", &light.cascadeDistributionExponent, 1.0f, 4.0f);
                changed |= UI::Volume("Cascade blend", &light.cascadeBlendFraction, 0.0f, 0.3f);
                changed |= UI::Volume("Depth bias", &light.depthBias, 0.0f, 4000.0f);
                changed |= UI::Volume("Slope bias", &light.slopeScaleBias, 0.0f, 8.0f);
                changed |= UI::Volume("Normal bias", &light.normalBias, 0.0f, 0.1f);
                changed |= UI::Volume("Far bias scale", &light.farBiasScale, 1.0f, 4.0f);
                ImGui::TreePop();
            }

            if (light.nearZ < 0.001f)
            {
                light.nearZ = 0.001f;
                changed = true;
            }
            if (light.farZ <= light.nearZ + 0.01f)
            {
                light.farZ = light.nearZ + 0.02f;
                changed = true;
            }
            if (light.shadowDistance < 1.0f)
            {
                light.shadowDistance = 1.0f;
                changed = true;
            }
            return changed;
        }

        // Cluster LOD error of the shadow cascades (mesh-shader path only), in shadow-map texels:
        // the shared value and a per-cascade override (`render.shadowlodthreshold`, task 20260903-todo038).
        // Renderer-wide like the BRDF below, not a DirectionalLight field.
        void DrawShadowLod(ApplicationCore& app)
        {
            if (!ImGui::TreeNode("Shadow LOD (cluster path)"))
            {
                return;
            }
            RenderEngine& renderer = Internal::RendererAccess::Get(app);
            float shared = renderer.GetClusterShadowLodThresholdPx();
            if (UI::Volume("Shared (texels)", &shared, 0.25f, 128.0f, "%.2f", true))
            {
                renderer.SetClusterShadowLodThresholdPx(shared);
            }
            Tooltip("Target LOD error in shadow-map texels. Larger = coarser shadow geometry, cheaper draw.\nOnly the mesh-shader (render.meshshader 1) shadow path uses it.");
            for (uint32_t c = 0; c < 4u; ++c)
            {
                ImGui::PushID(static_cast<int>(c));
                const float overridePx = renderer.GetClusterShadowCascadeLodOverridePx(c);
                bool overridden = overridePx >= 0.0f;
                char label[32];
                snprintf(label, sizeof(label), "Cascade %u", c);
                if (UI::Checkbox(label, &overridden))
                {
                    renderer.SetClusterShadowCascadeLodOverridePx(c, overridden ? shared : -1.0f);
                }
                ImGui::SameLine();
                float value = overridden ? overridePx : shared;
                ImGui::BeginDisabled(!overridden);
                if (UI::Volume("##texels", &value, 0.25f, 128.0f, "%.2f", true) && overridden)
                {
                    renderer.SetClusterShadowCascadeLodOverridePx(c, value);
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
            Tooltip("Checked = this cascade uses its own value; unchecked = follows the shared value.");
            ImGui::TreePop();
        }

        void DrawShading(ApplicationCore& app)
        {
            UI::SeparatorText("Shading");
            // BRDF-1: directional specular, exact or the UE4 / Filament approximations (`render.brdf`).
            RenderEngine& renderer = Internal::RendererAccess::Get(app);
            // Combo index = bits, except the last item, which is the neural MLP (bit 16).
            const uint32_t bits = renderer.GetDirectionalBrdfApprox();
            int brdfApprox = (bits & 16u) != 0 ? 4 : static_cast<int>(bits);
            if (UI::Combo("Directional BRDF", &brdfApprox,
                          "Exact\0Approx visibility\0Approx Fresnel\0Approx both\0Neural (MLP)\0"))
            {
                renderer.SetDirectionalBrdfApprox(brdfApprox == 4 ? 16u : static_cast<uint32_t>(brdfApprox));
            }
        }

        void DrawDisplay(ApplicationCore& app)
        {
            UI::SeparatorText("Display");
            DirectionalLightGizmo& gizmo = Tools::GetDirectionalLightGizmo(app);
            bool showGizmo = gizmo.IsVisible();
            if (UI::Checkbox("Show light gizmo", &showGizmo))
            {
                gizmo.SetVisible(showGizmo);
            }
            bool onSkybox = app.GetShowDirectionalLightOnSkybox();
            if (UI::Checkbox("Show sun on skybox", &onSkybox))
            {
                app.SetShowDirectionalLightOnSkybox(onSkybox);
            }
            if (onSkybox)
            {
                float radius = app.GetDirectionalLightOnSkyboxAngularRadius();
                if (UI::Angle("Skybox marker size", &radius, 0.1f, 15.0f))
                {
                    app.SetDirectionalLightOnSkyboxAngularRadius(radius);
                }
            }
        }
    }

    void DirectionalLightDetails::Draw(ApplicationCore& app)
    {
        // The point of dragging the sun is watching the scene follow, so apply every frame.
        UI::CommitScope realtime{UI::CommitPolicy::Realtime};

        DirectionalLight light = app.GetDirectionalLight();
        if (DrawLightValues(app, light))
        {
            app.SetDirectionalLight(light);
        }
        DrawShadowLod(app);
        DrawShading(app);
        DrawDisplay(app);
    }
}
