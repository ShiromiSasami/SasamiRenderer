#include "Renderer/Scene/MeshBuffer.h"
#include "Renderer/Scene/MeshBufferUploadUtility.h"
#include "Renderer/Toon/OutlineNormalBuilder.h"

namespace SasamiEngine::inline Renderer::Scene
{
    MeshBuffer::~MeshBuffer()
    {
        Release();
    }

    void MeshBuffer::Release()
    {
        m_gpuGeometryPreviousVb.clear();
        ReleaseDynamicVertices();
        ReleaseOutlineNormals();
        MeshBufferUploadUtility::Release(m_device, m_items);
    }

    void MeshBuffer::ReleaseOutlineNormals()
    {
        if (m_device) {
            for (RhiBufferHandle& handle : m_outlineNormals) {
                if (handle.IsValid()) {
                    m_device->DestroyRhiResource(handle);
                }
            }
        }
        m_outlineNormals.clear();
    }

    bool MeshBuffer::UploadOutlineNormals(GraphicsDevice& device, const std::vector<Mesh>& meshes)
    {
        // Upload() waited for the GPU before replacing the items; the old outline buffers were bound by the
        // same in-flight draws, so they can go now.
        ReleaseOutlineNormals();
        if (meshes.size() != m_items.size() || !device.GetCapabilities().supportsRhiResourceCreation) {
            return false;
        }
        m_outlineNormals.resize(m_items.size());
        for (size_t i = 0; i < meshes.size(); ++i) {
            if (meshes[i].vertices.empty() || m_items[i].vertexCount != meshes[i].vertices.size()) {
                continue;
            }
            const std::vector<std::array<float, 3>> normals = BuildOutlineNormals(meshes[i]);
            RhiBufferDesc desc{};
            desc.sizeInBytes = sizeof(float) * 3 * normals.size();
            desc.strideInBytes = sizeof(float) * 3;
            desc.usage = RhiBufferUsageFlags::Vertex;
            desc.memoryUsage = RhiMemoryUsage::CpuToGpu;
            desc.initialState = RhiResourceState::Common;
            m_outlineNormals[i] = device.CreateRhiBuffer(desc, normals.data());
        }
        return true;
    }

    size_t MeshBuffer::OutlineNormalMeshCount() const
    {
        size_t count = 0;
        for (const RhiBufferHandle& handle : m_outlineNormals) {
            count += handle.IsValid() ? 1u : 0u;
        }
        return count;
    }

    void MeshBuffer::BindOutlineStream(IRhiCommandEncoder* enc, size_t i) const
    {
        const GPUItem& item = m_items[i];
        RhiVertexBufferBinding binding{};
        if (m_outlineNormalsEnabled && i < m_outlineNormals.size() && m_outlineNormals[i].IsValid() &&
            !HasDynamicVertices(i) && !HasGpuGeometry(i)) {
            binding.buffer = m_outlineNormals[i];
            binding.strideInBytes = sizeof(float) * 3;
            binding.sizeInBytes = item.vertexCount * sizeof(float) * 3;
        } else if (item.rhiVb.IsValid() && item.vbv.SizeInBytes > offsetof(Vertex, normal)) {
            binding.buffer = item.rhiVb;
            binding.offsetInBytes = offsetof(Vertex, normal);
            binding.strideInBytes = item.vbv.StrideInBytes;
            binding.sizeInBytes = item.vbv.SizeInBytes - static_cast<uint32_t>(offsetof(Vertex, normal));
        } else {
            return;
        }
        enc->SetVertexBufferBindings(1, 1, &binding);
    }

    void MeshBuffer::ReleaseDynamicVertices()
    {
        for (auto& [index, dynamic] : m_dynamicVertices) {
            if (index < m_items.size()) {
                m_items[index].rhiVb = dynamic.uploadedVb;
                m_items[index].indirectArgs = {};
            }
            if (m_device) {
                dynamic.ring.Release(*m_device);
            }
        }
        m_dynamicVertices.clear();
    }

    bool MeshBuffer::Upload(GraphicsDevice& device, const std::vector<Mesh>& meshes,
                            const DeferredUploadSink* sink, const std::vector<uint8_t>* cpuWritableVertices)
    {
        // The utility releases the items itself, which would destroy a ring copy in place of the uploaded
        // buffer. Drain first for the same reason it does: in-flight draws may still read the copies.
        if (!m_dynamicVertices.empty()) {
            device.WaitForGPU();
            ReleaseDynamicVertices();
        }
        m_gpuGeometryPreviousVb.clear();
        ReleaseOutlineNormals();
        m_cpuWritableVertices = cpuWritableVertices ? *cpuWritableVertices : std::vector<uint8_t>{};
        return MeshBufferUploadUtility::Upload<Vertex>(device, meshes, m_device, m_items, sink, m_bufferMemory,
                                                       cpuWritableVertices);
    }

    bool MeshBuffer::IsVertexBufferCpuWritable(size_t i) const
    {
        if (i >= m_items.size() || HasGpuGeometry(i)) {
            return false;
        }
        if (const auto dynamic = m_dynamicVertices.find(i); dynamic != m_dynamicVertices.end()) {
            return !dynamic->second.ring.UsesGpuCopy();
        }
        return m_bufferMemory != RhiMemoryUsage::GpuOnly ||
               (i < m_cpuWritableVertices.size() && m_cpuWritableVertices[i] != 0);
    }

    void MeshBuffer::RecordDynamicVertexCopies(IRhiCommandEncoder& encoder)
    {
        for (auto& [index, dynamic] : m_dynamicVertices) {
            dynamic.ring.RecordCopies(encoder);
        }
    }

    D3D12_GPU_VIRTUAL_ADDRESS MeshBuffer::GetVertexBufferGpuVA(size_t i) const
    {
        if (i >= m_items.size()) {
            return 0;
        }
        const GPUItem& item = m_items[i];
        if (m_device && item.rhiVb.IsValid()) {
            if (const Resource* resource = m_device->GetD3D12CompatibilityResource(item.rhiVb);
                resource && resource->IsValid()) {
                return resource->GetGPUVirtualAddress();
            }
        }
        return item.vbv.BufferLocation;
    }

    D3D12_GPU_VIRTUAL_ADDRESS MeshBuffer::GetIndexBufferGpuVA(size_t i) const
    {
        if (i >= m_items.size()) {
            return 0;
        }
        const GPUItem& item = m_items[i];
        if (m_device && item.rhiIb.IsValid()) {
            if (const Resource* resource = m_device->GetD3D12CompatibilityResource(item.rhiIb);
                resource && resource->IsValid()) {
                return resource->GetGPUVirtualAddress();
            }
        }
        return item.ibv.BufferLocation;
    }

    bool MeshBuffer::SetDrawIndexCount(size_t i, UINT count)
    {
        if (i >= m_items.size()) {
            return false;
        }
        GPUItem& item = m_items[i];
        // ibv.SizeInBytes keeps the uploaded length (R32 indices) after indexCount was lowered.
        const UINT uploaded = item.ibv.SizeInBytes / sizeof(uint32_t);
        if (count == 0 || count > uploaded) {
            return false;
        }
        item.indexCount = count;
        return true;
    }

    bool MeshBuffer::SetGpuGeometry(size_t i, RhiBufferHandle vertexBuffer, RhiBufferHandle indirectArgs)
    {
        if (i >= m_items.size() || !vertexBuffer.IsValid() || !indirectArgs.IsValid()) {
            return false;
        }
        GPUItem& item = m_items[i];
        if (item.ibv.SizeInBytes == 0) {
            return false;
        }
        m_gpuGeometryPreviousVb.try_emplace(i, item.rhiVb);
        item.rhiVb = vertexBuffer;
        item.indirectArgs = indirectArgs;
        return true;
    }

    void MeshBuffer::ClearGpuGeometry(size_t i)
    {
        const auto it = m_gpuGeometryPreviousVb.find(i);
        if (it == m_gpuGeometryPreviousVb.end()) {
            return;
        }
        if (i < m_items.size()) {
            GPUItem& item = m_items[i];
            const auto dynamic = m_dynamicVertices.find(i);
            item.rhiVb = dynamic != m_dynamicVertices.end() ? dynamic->second.ring.Current() : it->second;
            item.indirectArgs = {};
        }
        m_gpuGeometryPreviousVb.erase(it);
    }

    bool MeshBuffer::WriteDynamicVertices(size_t i, const Vertex* vertices, size_t vertexCount, size_t first,
                                          size_t count, uint32_t slotCount, uint64_t frame, size_t* writtenVertices)
    {
        if (!m_device || !vertices || i >= m_items.size() || HasGpuGeometry(i)) {
            return false;
        }
        GPUItem& item = m_items[i];
        auto it = m_dynamicVertices.find(i);
        if (it == m_dynamicVertices.end()) {
            if (!item.rhiVb.IsValid() || item.vertexCount != vertexCount) {
                return false;
            }
            DynamicVertices dynamic;
            dynamic.uploadedVb = item.rhiVb;
            if (!dynamic.ring.Create(*m_device, vertices, vertexCount, slotCount, m_dynamicVertexGpuCopy)) {
                return false;
            }
            it = m_dynamicVertices.emplace(i, std::move(dynamic)).first;
        }
        if (!it->second.ring.Write(*m_device, vertices, vertexCount, first, count, frame)) {
            return false;
        }
        item.rhiVb = it->second.ring.Current();
        if (writtenVertices) {
            *writtenVertices = it->second.ring.LastWrittenVertices();
        }
        return true;
    }

    void MeshBuffer::Bind(IRhiCommandEncoder* enc, size_t i)
    {
        MeshBufferUploadUtility::Bind(enc, i, m_items);
        // Only once outline normals were requested (toon preset): other apps never bind slot 1.
        if (enc && i < m_items.size() && !m_outlineNormals.empty()) {
            BindOutlineStream(enc, i);
        }
    }
}
