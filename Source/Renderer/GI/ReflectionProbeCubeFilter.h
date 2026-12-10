#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "NativeTools/Compile/Shader/ShaderBlobCache.h"

#include <string>

namespace SasamiEngine::inline Renderer
{
    // GPU filtering of a captured reflection probe cube (RP-1). Reuses the sky kernels unchanged:
    //   Compute/Sky/AtmosphereCubeDownsample_CS.hlsl (2x2 box, one mip per dispatch, z = face)
    //   Compute/Sky/AtmospherePrefilter_CS.hlsl      (GGX importance sampling with PDF-based source mip,
    //                                                 Colbert & Krivanek 2007 / Karis 2013)
    // with a root signature of the same layout as AtmosphereSkyGenerator's:
    //   root 0 = 32 root constants b0 (AtmosphereConstants; only g_size and g_filter are read)
    //   root 1 = SRV table t0..t3 (t0-t2 unread here, t3 = source TextureCube with all mips)
    //   root 2 = UAV table u0 (RWTexture2DArray of one destination mip, 6 slices)
    //   root 3 = SRV table t4 (Texture2DArray of one source mip, downsample source)
    //   s0 = linear clamp static sampler
    // DX12 only.
    class ReflectionProbeCubeFilter
    {
    public:
        bool Initialize(IRHIDevice& device);   // root signature + both PSOs; false on failure (logged)
        bool IsReady() const { return m_ready; }

        // Caller has bound the descriptor heap. The destination mip `dstMip` UAV is in UNORDERED_ACCESS and
        // the source mip SRV is readable. dstSize = face size of the destination mip.
        void Downsample(CommandList* cmdList, GpuDescriptorHandle srcMipSrvTable, GpuDescriptorHandle dstMipUav,
                        UINT dstSize, UINT srcSize);
        // sourceCubeTable = 4-descriptor table whose slot 3 is the full-mip source TextureCube (readable).
        // One dispatch for one destination mip over all six faces.
        void Prefilter(CommandList* cmdList, GpuDescriptorHandle sourceCubeTable, GpuDescriptorHandle dstMipUav,
                       UINT dstSize, float roughness, UINT sampleCount, UINT sourceMipCount, UINT sourceFaceSize);

    private:
        bool CreateRootSignature(IRHIDevice& device);
        bool CreatePipeline(IRHIDevice& device, const std::string& computeProfile, const wchar_t* path,
                            ID3D12PipelineState*& out);

        bool m_ready = false;
        // Built through IRhiDevice; the device owns the root signature and PSOs, this class borrows them.
        RhiPipelineLayoutHandle m_layout{};
        ID3D12RootSignature* m_rootSignature = nullptr;
        ID3D12PipelineState* m_downsample = nullptr;
        ID3D12PipelineState* m_prefilter = nullptr;
        ShaderBlobCache m_shaderBlobCache;
    };
}
