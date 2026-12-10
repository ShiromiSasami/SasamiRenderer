#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::inline Renderer
{
    class FroxelFogVolume;
    class FluidHeightfieldSim;
    class WaterFogSheet;
    class WindHazeField;

    // VF-1a/1b: exponential height fog lit by the directional light through the CSM (Hillaire 2015
    // energy-conserving step integration). Froxel mode (default) first draws VolumetricFogInject_PS
    // over a 160x90 viewport into FroxelFogVolume (64 exponential slices, Wronski 2014), then the
    // full-screen VolumetricFog_PS samples it once per pixel; march mode ray-marches per pixel.
    // Either way the result is composited over SceneColor as final = scene * T + S. Froxel mode adds
    // temporal reprojection with a history clamp (VF-1c, VF-1c-2); point / spot lights scatter with
    // their shadow maps (VF-2, VF-2b), culled per froxel column (VF-2c). Extra media: the water fog sheet
    // (FG-1) and the wind haze (FG-2). DX12 only, like ContactShadow.
    struct VolumetricFogSettings
    {
        bool  enabled = false;
        float density = 0.02f;        // extinction sigma_t at baseHeight, 1/m
        float heightFalloff = 0.15f;  // 1/m above baseHeight
        float baseHeight = 0.0f;      // m
        float albedo = 0.9f;          // sigma_s / sigma_t
        float anisotropy = 0.6f;      // Henyey-Greenstein g
        float maxDistance = 150.0f;   // m, sky and far pixels march this far
        float steps = 48.0f;
        float sunScale = 1.0f;        // multiplies the directional light radiance
        float ambient[3] = { 0.02f, 0.025f, 0.03f }; // in-scatter radiance from the sky (by eye)
        bool  shadows = true;
        bool  froxel = true;          // VF-1b froxel volume (FroxelFogVolume) instead of the per-pixel march
        float noise = 0.0f;           // 0..1 blend toward a 2-octave value-noise medium
        // VF-1c (froxel mode): jitter each froxel's sample depth per frame and blend with the reprojected
        // previous frame. temporalBlend is the weight of the new sample (Hillaire 2015 uses ~5%).
        bool  temporal = true;
        float temporalBlend = 0.05f;
        // VF-1c-2: clamp the reprojected history to this frame's samples of the neighbouring slices.
        bool  historyReject = true;
        // VF-2: scale of the point/spot light in-scatter (0 = off).
        float localLights = 1.0f;
        // VF-2b: shadow that in-scatter with the lights' spot / point shadow maps (local shadow atlas).
        bool  localShadows = true;
        // VF-2c (froxel mode): evaluate per slice only the lights whose range the column's ray crosses there.
        bool  lightCulling = true;
    };

    class VolumetricFogRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag() const override { return "VolumetricFog"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        const VolumetricFogSettings& GetSettings() const { return m_settings; }
        void SetSettings(const VolumetricFogSettings& settings) { m_settings = settings; }

        // Owned by the Renderer; null (or not initialized) falls back to the per-pixel march.
        void SetFroxelVolume(FroxelFogVolume* volume) { m_froxelVolume = volume; }
        // FG-1: the water fog sheet and the heightfield it lies on (owned by the Renderer). While the sheet
        // is active its extinction is added to the medium (b2, t6, t7).
        void SetWaterFogSheet(const WaterFogSheet* sheet, const FluidHeightfieldSim* water)
        {
            m_waterFogSheet = sheet;
            m_water = water;
        }
        // FG-2: the wind haze field (owned by the Renderer). While it is active its extinction is added to
        // the medium in both modes (t9).
        void SetWindHaze(const WindHazeField* haze) { m_windHaze = haze; }

    private:
        VolumetricFogSettings m_settings;
        FroxelFogVolume* m_froxelVolume = nullptr;
        const WaterFogSheet* m_waterFogSheet = nullptr;
        const FluidHeightfieldSim* m_water = nullptr;
        const WindHazeField* m_windHaze = nullptr;
        // VF-1c: last frame's camera, for the reprojection. Execute is const in the pass interface.
        mutable float m_prevPV[16] = {};
        mutable float m_prevCameraPos[3] = {};
        mutable bool m_historyValid = false;
        mutable uint32_t m_frameCounter = 0;
    };
}
