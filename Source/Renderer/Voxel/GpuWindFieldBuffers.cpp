#include "Renderer/Voxel/GpuWindFieldBuffers.h"

#include "Renderer/RHI/RhiBufferHelpers.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"
#include "Renderer/Voxel/StaggeredVelocityGrid.h"

#include <vector>

namespace SasamiEngine::Renderer::Voxel
{
    GpuWindFieldBuffers::~GpuWindFieldBuffers()
    {
        Release();
    }

    bool GpuWindFieldBuffers::Upload(IRhiDevice& device, const SignedDistanceGrid& sdf, const StaggeredVelocityGrid& velocity,
                                     const VoxelGridDesc& desc, std::string& outError)
    {
        Release();
        const uint64_t dimX = desc.dimX;
        const uint64_t dimY = desc.dimY;
        const uint64_t dimZ = desc.dimZ;
        const std::vector<float>* sources[BUFFER_COUNT] = { &sdf.Values(), &velocity.UValues(), &velocity.VValues(),
                                                             &velocity.WValues() };
        if (dimX == 0 || dimY == 0 || dimZ == 0 || !(desc.voxelSize > 0.0f) || sources[0]->size() != dimX * dimY * dimZ
            || sources[1]->size() != (dimX + 1) * dimY * dimZ || sources[2]->size() != dimX * (dimY + 1) * dimZ
            || sources[3]->size() != dimX * dimY * (dimZ + 1)) {
            outError = "GpuWindFieldBuffers: field sizes do not match the grid description";
            return false;
        }
        for (uint32_t i = 0; i < BUFFER_COUNT; ++i) {
            m_buffers[i] = device.CreateRhiBuffer(
                RHI::RhiBufferHelpers::MakeBufferDesc(static_cast<uint64_t>(sources[i]->size()) * sizeof(float), sizeof(float),
                               RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured, RhiMemoryUsage::GpuOnly,
                               RhiResourceState::ShaderResource),
                sources[i]->data());
            m_counts[i] = sources[i]->size();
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
    }

    RhiGpuAddress GpuWindFieldBuffers::Address(uint32_t i) const
    {
        return m_device != nullptr && i < BUFFER_COUNT ? m_device->GetRhiBufferGpuAddress(m_buffers[i]) : 0;
    }
}
