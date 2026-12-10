#include "Application/Editor/CameraLensDetails.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Light/DirectionalLight.h"
#include "Application/Object/Camera.h"
#include "Application/UI/UIGate.h"
#include "Application/UI/UIVolume.h"
#include "Renderer/Runtime/Renderer.h"
#include "imgui.h"
#include "Application/UI/UIParts.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIText.h"

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        constexpr float PI = 3.14159265358979f;
        // "Look at the sun" leaves the sun this far off the view axis, so the ghosts spread out
        // along the light vector instead of piling up on the centre.
        constexpr float SUN_YAW_OFFSET = 0.25f;
        constexpr float SUN_PITCH_OFFSET = 0.12f;

        void DrawExposure(ApplicationCore& app)
        {
            UI::SeparatorText("Exposure");
            RenderEngine& renderer = Internal::RendererAccess::Get(app);
            bool autoExposure = renderer.GetAutoExposureEnabled();
            if (UI::Checkbox("Auto exposure", &autoExposure))
            {
                renderer.SetAutoExposureEnabled(autoExposure);
            }
            if (!autoExposure)
            {
                float exposure = app.GetExposure();
                if (UI::Volume("Exposure", &exposure, 0.1f, 8.0f, "%.2f", true))
                {
                    app.SetExposure(exposure);
                }
                return;
            }

            // Reinhard 2002 key over the GPU-metered log-average luminance, adapted over time.
            AutoExposureSettings settings = renderer.GetAutoExposureSettings();
            bool changed = false;
            changed |= UI::SliderFloat("Key", &settings.key, 0.02f, 1.0f, "%.3f");
            changed |= UI::SliderFloat("Compensation (EV)", &settings.compensationEv, -4.0f, 4.0f, "%.2f");
            changed |= UI::SliderFloat("Min exposure", &settings.minExposure, 0.01f, 4.0f, "%.2f");
            changed |= UI::SliderFloat("Max exposure", &settings.maxExposure, 0.5f, 256.0f, "%.1f");
            changed |= UI::SliderFloat("Adaptation speed", &settings.speed, 0.0f, 10.0f, "%.2f");
            if (changed)
            {
                if (settings.minExposure > settings.maxExposure)
                {
                    settings.maxExposure = settings.minExposure;
                }
                renderer.SetAutoExposureSettings(settings);
            }
            const AutoExposure& meter = renderer.GetAutoExposure();
            UI::TextDisabled("Exposure %.3f (target %.3f), average luminance %.4f",
                             renderer.GetEffectiveExposure(), meter.GetTargetExposure(),
                             meter.GetAverageLuminance());
        }

        void DrawLensFlare(ApplicationCore& app, Camera& viewCamera)
        {
            UI::SeparatorText("Lens flare");
            RenderEngine& renderer = Internal::RendererAccess::Get(app);

            bool enabled = renderer.GetLensFlareEnabled();
            if (UI::Checkbox("Enable", &enabled))
            {
                renderer.SetLensFlareEnabled(enabled);
            }
            int mode = renderer.GetLensFlareMode();
            if (UI::Combo("Method", &mode, "Sprite table\0Silicon Studio (CEDEC 2019)\0Ray traced (RE:2023)\0"))
            {
                renderer.SetLensFlareMode(mode);
            }
            float intensity = renderer.GetLensFlareIntensity();
            if (UI::SliderFloat("Intensity", &intensity, 0.0f, 10.0f, "%.2f"))
            {
                renderer.SetLensFlareIntensity(intensity);
            }
            int blades = renderer.GetLensFlareBladeCount();
            if (UI::SliderInt("Aperture blades", &blades, 3, 12))
            {
                renderer.SetLensFlareBladeCount(blades);
            }
            if (UI::Button("Look at the sun"))
            {
                // Camera and lights share Math::DirectionFromYawPitch, and the light direction points
                // away from the sun, so the sun is at yaw + pi, -pitch.
                const DirectionalLight light = app.GetDirectionalLight();
                viewCamera.SetYawPitch(light.yaw + PI + SUN_YAW_OFFSET, -light.pitch + SUN_PITCH_OFFSET);
            }
            UI::TextDisabled("The flare shows only while the sun is on screen and not occluded.");

            if (ImGui::TreeNode("Per-ghost randomness (Silicon Studio)"))
            {
                UI::Gate gate{mode == 1, "only the Silicon Studio method uses these"};
                LensFlareRandomness randomness = renderer.GetLensFlareRandomness();
                bool changed = false;
                changed |= UI::SliderFloat("Rotation", &randomness.rotate, 0.0f, 1.0f, "%.2f");
                changed |= UI::SliderFloat("Deformation", &randomness.deform, 0.0f, 1.0f, "%.2f");
                changed |= UI::SliderFloat("Ring direction", &randomness.ringDirection, 0.0f, 1.0f, "%.2f");
                changed |= UI::SliderFloat("Ring edge", &randomness.ringEdge, 0.0f, 1.0f, "%.2f");
                changed |= UI::SliderFloat("Chromatic aberration", &randomness.chromatic, 0.0f, 0.3f, "%.3f");
                if (changed)
                {
                    renderer.SetLensFlareRandomness(randomness);
                }
                if (UI::Button("Off (all 0)"))
                {
                    renderer.SetLensFlareRandomness(LensFlareRandomness{});
                }
                ImGui::SameLine();
                if (UI::Button("Suggested"))
                {
                    renderer.SetLensFlareRandomness(LensFlareRandomness{ 1.0f, 0.5f, 0.6f, 0.6f, 0.08f });
                }
                ImGui::TreePop();
            }
        }
    }

    void CameraLensDetails::Draw(ApplicationCore& app, Camera& viewCamera)
    {
        DrawExposure(app);
        DrawLensFlare(app, viewCamera);
    }
}
