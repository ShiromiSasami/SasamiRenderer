#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Fluid/GpuParticleVolumeSplatter.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/Passes/Fluid/ParticleVolumeTemporal.h"

#include <cstdint>

namespace SasamiEngine::Renderer
{
    // Shading parameters of ParticleVolumeRenderPass (all in world units / linear radiance).
    struct ParticleVolumeStyle
    {
        float smokeExtinction = 0.3f;   // sigma_t per unit smoke density per metre
        float flameExtinction = 0.35f;  // sigma_t per unit flame density per metre (flames are thin)
        float flameEmission = 6.0f;     // emitted radiance scale of the blackbody colour
        float sootDarkening = 0.75f;    // albedo drop at soot 1 (smoke off the fire)
        // Worley detail erosion (Schneider 2015): 0 = off. Cuts the thin edges into billows.
        float detailErosion = 0.0f;
        float detailPeriodCells = 3.0f; // base noise period in grid cells
        float detailRiseSpeed = 0.6f;   // m/s the noise drifts upward (scene time)
        // Temporal accumulation (ParticleVolumeTemporal): the march jitter changes every frame and the result
        // is blended with the reprojected history. false = the old single-frame draw straight into SceneColor.
        bool temporal = true;
        float temporalBlend = 0.1f;     // weight of the current frame
    };

    // Ray-marches a particle density grid (the wind fire/smoke splat: built on the CPU by ParticleSplatGrid and
    // uploaded with SetVolumeData, or splatted on the GPU from SetVolumeParticles) as a participating medium and blends it over SceneColor. Each cell is a float4
    // (smokeDensity, soot 0..1, flameDensity, flameAge 0..1). Smoke scatters sunlight (Beer-Lambert
    // with a short self-shadow march and a Henyey-Greenstein phase, as SmokeVolume_PS); flames emit
    // blackbody light (Nguyen, Fedkiw & Jensen 2002) and absorb little. Each step is integrated
    // analytically, (S - S e^(-sigma_t d)) / sigma_t (Hillaire 2015, slide 28), so the result does
    // not depend on the step length the way a plain Riemann sum does.
    // The grid buffer is read as a root SRV and the march CB comes from the D3D12 frame coordinator:
    // DX12-only for now (debt; the render graph itself does not run on the other backends).
    class ParticleVolumeRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag()      const override { return "ParticleVolume"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        bool Initialize(IRHIDevice& device);
        void Shutdown();

        // Copies the grid (dims product * 4 floats) into the next ring slot. Call once per frame at
        // most; an unchanged `version` is ignored. Returns false when the upload failed.
        bool SetVolumeData(const float origin[3], float cellSize, const uint32_t dims[3], const float* cells,
                           uint64_t version);
        // GPU splat (GpuParticleVolumeSplatter): uploads the particles instead of the cells; the pass splats them
        // at Execute. Whichever of SetVolumeData / SetVolumeParticles ran last is drawn.
        bool SetVolumeParticles(const Fluid::SplatGridDesc& desc, const Fluid::ParticleVolumeParticle* particles,
                                uint32_t count, float smokeDensityCap, uint64_t version);
        // See GpuParticleVolumeSplatter::CompareWithCpu (cells of the last GPU splat).
        bool CompareGpuCells(const float* cpuCells, uint64_t cellCount, float outMaxError[4]);
        bool UsesGpuSplat() const { return m_useGpuSplat; }
        void SetStyle(const ParticleVolumeStyle& style);
        const ParticleVolumeStyle& Style() const { return m_style; }

        bool IsInitialized() const { return m_initialized; }
        bool IsEnabled()     const { return m_enabled; }
        void SetEnabled(bool e)    { m_enabled = e; }

    private:
        static constexpr uint32_t RING_SIZE = 4;  // assumes fewer than 4 frames in flight (unverified)

        bool CreatePipeline(IRHIDevice& device);

        IRHIDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_pipelineLayout{};
        RhiPipelineHandle       m_pipeline{};
        RhiPipelineLayoutHandle m_pipelineLayoutBindable{};
        RhiPipelineHandle       m_pipelineBindable{};

        // Mutable: Execute is const but records the GPU splat and advances the temporal history.
        mutable Fluid::GpuParticleVolumeSplatter m_splatter;
        mutable ParticleVolumeTemporal m_temporal;
        mutable uint32_t m_frameCounter = 0;   // jitter index, VolumetricFogRenderPass style
        bool m_useGpuSplat = false;

        RhiBufferHandle m_ring[RING_SIZE]{};
        uint64_t m_ringCapacity = 0;    // bytes per slot
        uint32_t m_current = 0;         // slot Execute reads
        bool m_hasData = false;
        uint64_t m_version = ~0ull;
        float m_origin[3] = { 0.0f, 0.0f, 0.0f };
        float m_cellSize = 1.0f;
        uint32_t m_dims[3] = { 0, 0, 0 };
        ParticleVolumeStyle m_style;

        bool m_initialized = false;
        bool m_enabled = false;
    };
}

namespace SasamiEngine { using namespace Renderer; }
