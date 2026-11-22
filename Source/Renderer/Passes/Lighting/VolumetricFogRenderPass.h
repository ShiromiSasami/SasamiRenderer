#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

namespace SasamiEngine::Render
{
    class FroxelFogVolume;

    // VF-1a/1b: exponential height fog lit by the directional light through the CSM (Hillaire 2015
    // energy-conserving step integration). Froxel mode (default) first draws VolumetricFogInject_PS
    // over a 160x90 viewport into FroxelFogVolume (64 exponential slices, Wronski 2014), then the
    // full-screen VolumetricFog_PS samples it once per pixel; march mode ray-marches per pixel.
    // Either way the result is composited over SceneColor as final = scene * T + S. No temporal
    // reprojection or local lights yet (VF-2). DX12 only, like ContactShadow.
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

    private:
        VolumetricFogSettings m_settings;
        FroxelFogVolume* m_froxelVolume = nullptr;
    };
}

namespace SasamiEngine { using namespace Render; }
