#pragma once

#include "Renderer/Fluid/ParticleSplatGrid.h"
#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>

namespace SasamiEngine::Renderer::Fluid
{
    // One particle of the gas volume, as uploaded (32 bytes, mirrored by ParticleVolumeSplat_CS.hlsl).
    struct ParticleVolumeParticle
    {
        float position[3] = { 0.0f, 0.0f, 0.0f };
        float radius = 0.0f;
        float weight = 1.0f;
        float attribute = 0.0f;   // smoke: soot 0..1, flame: age 0..1
        uint32_t channel = 0;     // PARTICLE_VOLUME_SMOKE / PARTICLE_VOLUME_FLAME
        uint32_t pad = 0;
    };
    static_assert(sizeof(ParticleVolumeParticle) == 32, "ParticleVolumeParticle must stay 32 bytes");

    constexpr uint32_t PARTICLE_VOLUME_SMOKE = 0;
    constexpr uint32_t PARTICLE_VOLUME_FLAME = 1;

    // GPU version of the gas volume splat that WindEffectsOverlay::BuildVolume does on the CPU (two
    // ParticleSplatGrid::SplatAll on one grid desc, then the float4 pack). The CPU uploads only the particles
    // (32 B each instead of 16 B per cell), and three compute passes build the same float4 cells
    // (smokeDensity soft-capped, soot, flameDensity, flameAge) that ParticleVolume_PS reads:
    //   clear  -> 4 uint accumulators per cell
    //   splat  -> one thread per particle, k = (1-s^2)^3 (Zhu & Bridson 2005) added to every cell centre within
    //             the radius as fixed point (x 2^16) with InterlockedAdd, as in the particle-to-grid step of
    //             GPU MPM solvers (Gao et al. 2018). Integer sums do not depend on the order, so the result
    //             is deterministic; it differs from the CPU float sums only by the rounding of each term.
    //   pack   -> float4 cells, the same expressions as the CPU pack loop.
    // Built only through IRhiDevice / IRhiCommandEncoder with inline root descriptors (no descriptor heap);
    // the shaders are DXIL, so this is DX12-only like the rest of the volume.
    class GpuParticleVolumeSplatter
    {
    public:
        bool Initialize(IRhiDevice& device);
        void Shutdown();
        bool IsInitialized() const { return m_device != nullptr; }

        // Copies the particles and the grid desc into the next ring slot (an unchanged `version` is ignored).
        // `smokeDensityCap` is the soft cap of the packed smoke density (cap * (1 - e^(-d / cap))).
        // count 0 or an empty desc clears HasData(). Call once per frame at most.
        bool SetParticles(const SplatGridDesc& desc, const ParticleVolumeParticle* particles, uint32_t count,
                          float smokeDensityCap, uint64_t version);
        bool HasData() const { return m_hasData; }
        const SplatGridDesc& Desc() const { return m_desc; }

        // Records clear, splat and pack into `enc` for the slot SetParticles wrote last, and leaves the cell
        // buffer in ShaderResource. Returns its GPU address (float4 per cell, x fastest), or 0 when there is
        // nothing to draw or recording failed.
        RhiGpuAddress Record(IRhiCommandEncoder& enc);

        // Debug check: waits for the GPU, reads back the cells the last Record produced and compares them with
        // `cpuCells` (CellCount() * 4 floats, same layout). Writes the largest absolute difference per channel.
        bool CompareWithCpu(const float* cpuCells, uint64_t cellCount, float outMaxError[4]);

    private:
        static constexpr uint32_t RING_SIZE = 4;  // as ParticleVolumeRenderPass: fewer than 4 frames in flight

        bool CreatePipelines();
        bool EnsureCellCapacity(uint64_t cellCount);
        bool EnsureParticleCapacity(uint32_t count);

        IRhiDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_layout{};
        RhiPipelineLayoutHandle m_layoutBindable{};
        RhiPipelineHandle m_clearPipeline{};
        RhiPipelineHandle m_splatPipeline{};
        RhiPipelineHandle m_packPipeline{};

        RhiBufferHandle m_particleRing[RING_SIZE]{};   // CpuToGpu, ParticleVolumeParticle
        uint32_t m_particleCapacity = 0;               // particles per slot
        RhiBufferHandle m_constantRing[RING_SIZE]{};   // CpuToGpu, 256 B
        RhiBufferHandle m_accumulators{};              // GpuOnly UAV, 4 uint per cell
        RhiBufferHandle m_cells{};                     // GpuOnly UAV / SRV, float4 per cell
        uint64_t m_cellCapacity = 0;                   // cells
        bool m_cellsReadable = false;                  // m_cells is in ShaderResource (else UnorderedAccess)

        uint32_t m_current = 0;
        uint32_t m_count = 0;
        uint64_t m_version = ~0ull;
        bool m_hasData = false;
        SplatGridDesc m_desc;
    };
}

namespace SasamiEngine { using namespace Renderer; }
