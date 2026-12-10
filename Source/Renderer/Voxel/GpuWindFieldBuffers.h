#pragma once

#include "Renderer/RHI/RhiDevice.h"
#include "Renderer/Voxel/CpuSurfaceVoxelizer.h"
#include "Renderer/Voxel/SparseWindLattice.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::inline Renderer::Simulation { class StaggeredVelocityGrid; }

namespace SasamiEngine::inline Renderer::Voxel
{
    class SignedDistanceGrid;
    using Renderer::Simulation::StaggeredVelocityGrid;

    // A projected wind field (voxel SDF + MAC u / v / w) as four GpuOnly structured float buffers,
    // in the layout Shaders/Compute/Voxel/WindFieldSampling.hlsli reads (t-registers bound by the
    // caller as inline root SRVs). Used by the particle character's GPU wind (stage 2b-3a-2).
    // Also the field storage of GpuWindParticleStepper (each owner still uploads its own copy).
    // Destroying the buffers is immediate (DX12): the caller waits for the GPU first. DX12 only for
    // now, like every root-SRV user (GetRhiBufferGpuAddress returns 0 elsewhere).
    class GpuWindFieldBuffers
    {
    public:
        static constexpr uint32_t BUFFER_COUNT = 4;   // sdf, u, v, w

        ~GpuWindFieldBuffers();

        // `sdf` in voxel units on the grid of `velocity` (ProjectedWindField::Grid()), described by `desc`.
        bool Upload(IRhiDevice& device, const SignedDistanceGrid& sdf, const StaggeredVelocityGrid& velocity,
                    const VoxelGridDesc& desc, std::string& outError);
        // The same field as four NanoVDB float grids (BuildSparseLattice), for the WIND_FIELD_NANOVDB
        // shaders (WindParticleStepNano_CS); `options` bounds the read error. `outStats` (optional,
        // BUFFER_COUNT entries) gets each lattice's stats.
        bool UploadSparse(IRhiDevice& device, const SignedDistanceGrid& sdf, const StaggeredVelocityGrid& velocity,
                          const VoxelGridDesc& desc, const SparseWindFieldOptions& options, std::string& outError,
                          SparseLatticeStats* outStats = nullptr);
        void Release();
        bool IsValid() const { return m_device != nullptr; }
        bool IsSparse() const { return m_sparse; }

        // Buffer `i` (0 sdf, 1 u, 2 v, 3 w).
        RhiGpuAddress Address(uint32_t i) const;
        RhiBufferHandle Buffer(uint32_t i) const { return i < BUFFER_COUNT ? m_buffers[i] : RhiBufferHandle{}; }
        // 4-byte elements per buffer (floats, or uint words of the NanoVDB grid when sparse).
        uint64_t ElementCount(uint32_t i) const { return i < BUFFER_COUNT ? m_counts[i] : 0; }
        const VoxelGridDesc& Desc() const { return m_desc; }

    private:
        bool CreateBuffers(IRhiDevice& device, const void* const data[BUFFER_COUNT], const uint64_t counts[BUFFER_COUNT],
                           const VoxelGridDesc& desc, std::string& outError);
        static bool CheckSizes(const SignedDistanceGrid& sdf, const StaggeredVelocityGrid& velocity, const VoxelGridDesc& desc,
                               std::string& outError);

        IRhiDevice* m_device = nullptr;
        RhiBufferHandle m_buffers[BUFFER_COUNT]{};
        uint64_t m_counts[BUFFER_COUNT]{};   // 4-byte elements per buffer
        VoxelGridDesc m_desc{};
        bool m_sparse = false;
    };
}
