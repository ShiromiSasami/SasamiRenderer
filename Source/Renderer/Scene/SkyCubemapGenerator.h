#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "NativeTools/Compile/Shader/ShaderBlobCache.h"

#include <functional>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Scene
{
    // GPU port of RendererMathUtility::GenerateSkyCubemapFromEquirect and its mip
    // chain builder (see Skybox::UploadHdrSkyboxTexture). Runs two compute shaders --
    // equirect->cube mip0, then a per-mip box-filter downsample -- instead of the
    // ~9.93s CPU path measured for a 2048^2 x 6 face cube.
    class SkyCubemapGenerator
    {
    public:
        using SrvAllocFn = std::function<bool(UINT count, CpuDescriptorHandle&, GpuDescriptorHandle&)>;

        // srvHeap should be the descriptor heap backing srvAlloc so Generate() can bind
        // it on the command list before dispatching. If omitted, the caller must ensure
        // that heap is already bound on cmdList before calling Generate() (D3D12's
        // SetDescriptorHeaps state persists on the command list until changed).
        bool Initialize(IRHIDevice& device, const std::string& computeProfile, SrvAllocFn srvAlloc, DescriptorHeap* srvHeap = nullptr);
        bool IsReady() const { return m_ready; }

        // Records the whole generation into cmdList. Creates outCube itself.
        // On success outCube has: 6 array slices, `faceSize` base, mip chain down to 1x1,
        // DXGI_FORMAT_R16G16B16A16_FLOAT, ALLOW_UNORDERED_ACCESS, and is left in
        // D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE.
        // equirectRgb is tightly packed 3 floats per pixel (RGB).
        bool Generate(CommandList* cmdList,
                      const std::vector<float>& equirectRgb,
                      UINT srcWidth,
                      UINT srcHeight,
                      UINT faceSize,
                      Resource& outCube);

        // Moves the source equirect texture and its upload heap into out. Only the command list the
        // last Generate() recorded into reads them; the caller keeps them until that list has run.
        // The next Generate() creates both again.
        void TakeTransientResources(std::vector<Resource>& out);

    private:
        bool CreateFromEquirectPipeline(IRHIDevice& device, const std::string& computeProfile);
        bool CreateDownsamplePipeline(IRHIDevice& device, const std::string& computeProfile);
        bool CreatePipeline(IRHIDevice& device, const std::string& computeProfile, const RhiStaticSamplerDesc* sampler,
                            const wchar_t* path, RhiPipelineLayoutHandle& layout, ID3D12RootSignature*& rootSignature,
                            ID3D12PipelineState*& pipeline);
        bool UploadEquirectTexture(CommandList* cmdList, const std::vector<float>& equirectRgb, UINT srcWidth, UINT srcHeight);
        bool EnsureDescriptors(UINT faceSize, UINT mipLevels);

        IRHIDevice* m_device = nullptr;
        SrvAllocFn m_srvAlloc;
        DescriptorHeap* m_srvHeap = nullptr;
        bool m_ready = false;

        // Built through IRhiDevice; the device owns the root signatures and PSOs, this class borrows them.
        RhiPipelineLayoutHandle m_fromEquirectLayout{};
        ID3D12RootSignature* m_fromEquirectRootSignature = nullptr;
        ID3D12PipelineState* m_fromEquirectPipelineState = nullptr;
        RhiPipelineLayoutHandle m_downsampleLayout{};
        ID3D12RootSignature* m_downsampleRootSignature = nullptr;
        ID3D12PipelineState* m_downsamplePipelineState = nullptr;

        // Memoizes shader blobs across both pipeline-init functions above.
        ShaderBlobCache m_shaderBlobCache;

        // Source equirect texture + its upload heap. Both must outlive the GPU-side
        // UpdateSubresources copy and the dispatches recorded into cmdList; Skybox hands them
        // to the renderer's fence-retired list through TakeTransientResources.
        Resource m_equirectTexture;
        Resource m_equirectUpload;

        CpuDescriptorHandle m_equirectSrvCpu{};
        GpuDescriptorHandle m_equirectSrvGpu{};

        // Descriptor slots for the cube mip chain, indexed by mip level. Allocated
        // once per distinct faceSize and reused across Generate() calls; the views
        // bound to these slots are re-pointed at the current call's outCube every
        // time since a new cube resource is created each Generate() call.
        UINT m_cachedFaceSize = 0;
        UINT m_cachedMipLevels = 0;
        std::vector<CpuDescriptorHandle> m_mipUavCpu;
        std::vector<GpuDescriptorHandle> m_mipUavGpu;
        std::vector<CpuDescriptorHandle> m_mipSrvCpu;
        std::vector<GpuDescriptorHandle> m_mipSrvGpu;
    };
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
