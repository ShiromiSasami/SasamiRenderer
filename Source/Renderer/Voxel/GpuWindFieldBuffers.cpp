#include "Renderer/Voxel/GpuWindFieldBuffers.h"

#include "Renderer/RHI/RhiBufferHelpers.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"
#include "Renderer/Voxel/StaggeredVelocityGrid.h"

#include <vector>

namespace SasamiEngine::inline Renderer::Voxel
{
    GpuWindFieldBuffers::~GpuWindFieldBuffers()
    {
        Release();
    }

    bool GpuWindFieldBuffers::CheckSizes(const SignedDistanceGrid& sdf, const StaggeredVelocityGrid& velocity,
                                         const VoxelGridDesc& desc, std::string& outError)
    {
        const uint64_t dimX = desc.dimX;
        const uint64_t dimY = desc.dimY;
        const uint64_t dimZ = desc.dimZ;
        if (dimX == 0 || dimY == 0 || dimZ == 0 || !(desc.voxelSize > 0.0f) || sdf.Values().size() != dimX * dimY * dimZ
            || velocity.UValues().size() != (dimX + 1) * dimY * dimZ || velocity.VValues().size() != dimX * (dimY + 1) * dimZ
            || velocity.WValues().size() != dimX * dimY * (dimZ + 1)) {
            outError = "GpuWindFieldBuffers: field sizes do not match the grid description";
            return false;
        }
        return true;
    }

    bool GpuWindFieldBuffers::Upload(IRhiDevice& device, const SignedDistanceGrid& sdf, const StaggeredVelocityGrid& velocity,
                                     const VoxelGridDesc& desc, std::string& outError)
    {
        Release();
        if (!CheckSizes(sdf, velocity, desc, outError)) {
            return false;
        }
        const std::vector<float>* sources[BUFFER_COUNT] = { &sdf.Values(), &velocity.UValues(), &velocity.VValues(),
                                                             &velocity.WValues() };
        const void* data[BUFFER_COUNT];
        uint64_t counts[BUFFER_COUNT];
        for (uint32_t i = 0; i < BUFFER_COUNT; ++i) {
            data[i] = sources[i]->data();
            counts[i] = sources[i]->size();
        }
        return CreateBuffers(device, data, counts, desc, outError);
    }

    bool GpuWindFieldBuffers::UploadSparse(IRhiDevice& device, const SignedDistanceGrid& sdf,
                                           const StaggeredVelocityGrid& velocity, const VoxelGridDesc& desc,
                                           const SparseWindFieldOptions& options, std::string& outError,
                                           SparseLatticeStats* outStats)
    {
        Release();
        if (!CheckSizes(sdf, velocity, desc, outError)) {
            return false;
        }
        const std::vector<float>* sources[BUFFER_COUNT] = { &sdf.Values(), &velocity.UValues(), &velocity.VValues(),
                                                             &velocity.WValues() };
        const uint32_t dims[BUFFER_COUNT][3] = { { desc.dimX, desc.dimY, desc.dimZ },
                                                 { desc.dimX + 1, desc.dimY, desc.dimZ },
                                                 { desc.dimX, desc.dimY + 1, desc.dimZ },
                                                 { desc.dimX, desc.dimY, desc.dimZ + 1 } };
        std::vector<uint32_t> words[BUFFER_COUNT];
        const void* data[BUFFER_COUNT];
        uint64_t counts[BUFFER_COUNT];
        for (uint32_t i = 0; i < BUFFER_COUNT; ++i) {
            SparseLatticeStats stats;
            if (!BuildSparseLattice(*sources[i], dims[i][0], dims[i][1], dims[i][2], i == 0 ? options.sdfTolerance : options.velocityTolerance,
                                    words[i], stats, outError)) {
                return false;
            }
            if (outStats != nullptr) {
                outStats[i] = stats;
            }
            data[i] = words[i].data();
            counts[i] = words[i].size();
        }
        if (!CreateBuffers(device, data, counts, desc, outError)) {
            return false;
        }
        m_sparse = true;
        return true;
    }

    bool GpuWindFieldBuffers::CreateBuffers(IRhiDevice& device, const void* const data[BUFFER_COUNT],
                                            const uint64_t counts[BUFFER_COUNT], const VoxelGridDesc& desc,
                                            std::string& outError)
    {
        for (uint32_t i = 0; i < BUFFER_COUNT; ++i) {
            m_buffers[i] = device.CreateRhiBuffer(
                RHI::RhiBufferHelpers::MakeBufferDesc(counts[i] * sizeof(float), sizeof(float),
                               RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured, RhiMemoryUsage::GpuOnly,
                               RhiResourceState::ShaderResource),
                data[i]);
            m_counts[i] = counts[i];
            if (!m_buffers[i].IsValid()) {
                m_device = &device;
                Release();
                outError = "GpuWindFieldBuffers: failed to create a field buffer";
                return false;
            }
        }
        m_device = &device;
        m_desc = desc;
        return true;
    }

    void GpuWindFieldBuffers::Release()
    {
        if (m_device != nullptr) {
            for (RhiBufferHandle& buffer : m_buffers) {
                if (buffer.IsValid()) {
                    m_device->DestroyRhiResource(buffer);
                }
                buffer = {};
            }
        }
        for (uint64_t& count : m_counts) {
            count = 0;
        }
        m_device = nullptr;
        m_desc = {};
        m_sparse = false;
    }

    RhiGpuAddress GpuWindFieldBuffers::Address(uint32_t i) const
    {
        return m_device != nullptr && i < BUFFER_COUNT ? m_device->GetRhiBufferGpuAddress(m_buffers[i]) : 0;
    }
}
