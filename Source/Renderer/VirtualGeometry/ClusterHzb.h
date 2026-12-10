#pragma once

#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    // VG-a: reverse-Z min pyramid of the scene depth for the two-pass cluster occlusion (Karis 2021,
    // "Nanite: A Deep Dive"; Unity Japan VMesh, CEDEC 2024). One StructuredBuffer<float> with every
    // level packed as Culling::GpuHzbBuilder::ComputeLayout lays them out, footprint as
    // HzbDownsample_CS (RasterGrid 2010). Built inside the frame's command list from SceneDepth
    // (Shaders/Compute/Culling/ClusterHzb_CS.hlsl). DX12-only like ClusterGpuCulling.
    class ClusterHzb
    {
    public:
        ~ClusterHzb();

        bool Initialize(GraphicsDevice& device);
        void Release();
        bool IsInitialized() const { return m_device != nullptr && m_copyPso && m_downsamplePso; }

        // depthSrv: shader-visible descriptor of a Texture2D<float> SRV of the depth; the caller has set
        // the descriptor heap and put the depth in a state that includes NON_PIXEL_SHADER_RESOURCE.
        // Reallocates the pyramid when the size changes (the old buffer lives kRetireRecords more
        // Record calls). Leaves the pyramid in NON_PIXEL_SHADER_RESOURCE.
        bool Record(CommandList& cmdList, D3D12_GPU_DESCRIPTOR_HANDLE depthSrv, uint32_t width, uint32_t height,
                    const float viewProj[16]);

        // Shadow-cascade variant: depthArraySrv is a Texture2DArray SRV of the cascade maps and level 0
        // is built directly at (width >> reduceShift) x (height >> reduceShift), each texel the min of
        // its footprint in slice arraySlice. originX/Y offset the width x height source region inside the
        // slice (the cascade rect of a shadow atlas; 0 for the array layout). Same states and retirement as Record.
        bool RecordArraySlice(CommandList& cmdList, D3D12_GPU_DESCRIPTOR_HANDLE depthArraySrv, uint32_t arraySlice,
                              uint32_t originX, uint32_t originY,
                              uint32_t width, uint32_t height, uint32_t reduceShift, const float viewProj[16]);

        // width/height are the SOURCE depth size (level 0 may be smaller, see RecordArraySlice).
        bool IsValidFor(uint32_t width, uint32_t height) const
        {
            return m_recorded && m_srcWidth == width && m_srcHeight == height;
        }
        D3D12_GPU_VIRTUAL_ADDRESS GetPyramidVA() const;
        uint32_t Width() const { return m_width; }
        uint32_t Height() const { return m_height; }
        uint32_t LevelCount() const { return m_levelCount; }
        const float* ViewProjection() const { return m_viewProj; }

    private:
        static constexpr uint32_t kRetireRecords = 8;

        struct RetiredPyramid
        {
            RhiBufferHandle handle{};
            uint32_t recordsRemaining = 0;
        };

        bool CreateRootSignatureAndPsos();
        bool EnsurePyramid(uint32_t width, uint32_t height);
        void TickRetired();
        // Level 0 is already written; downsamples the rest and leaves the pyramid readable.
        void RecordDownsampleAndFinish(ID3D12GraphicsCommandList* cl, uint32_t srcWidth, uint32_t srcHeight,
                                       const float viewProj[16]);

        GraphicsDevice* m_device = nullptr;
        // Borrowed from the device (created through IRhiDevice, released with it). Kept across
        // Release() so a later Initialize on the same device reuses them instead of creating more.
        GraphicsDevice* m_pipelineDevice = nullptr;
        RhiPipelineLayoutHandle m_layout{};
        ID3D12RootSignature* m_rootSignature = nullptr;
        ID3D12PipelineState* m_copyPso = nullptr;
        ID3D12PipelineState* m_copyArrayPso = nullptr;
        ID3D12PipelineState* m_downsamplePso = nullptr;

        RhiBufferHandle m_pyramidHandle{};
        Resource* m_pyramidCompat = nullptr;
        D3D12_RESOURCE_STATES m_pyramidState = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        std::vector<RetiredPyramid> m_retired;

        uint32_t m_width = 0;
        uint32_t m_height = 0;
        uint32_t m_levelCount = 0;
        uint32_t m_srcWidth = 0;    // depth size the pyramid was built from
        uint32_t m_srcHeight = 0;
        bool m_recorded = false;
        float m_viewProj[16] = {};
    };
}
