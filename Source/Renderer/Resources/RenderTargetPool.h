#pragma once
#include "Renderer/RHI/GraphicsDevice.h"
#include <cstdint>
#include <functional>
#include <vector>

namespace SasamiEngine::inline Renderer::Resources
{
    using SrvAllocFn = std::function<bool(UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu)>;

    class RenderTargetPool
    {
    public:
        bool Initialize(IRHIDevice& device, UINT width, UINT height, UINT bufferCount, const SrvAllocFn& allocFn);
        void OnResize(IRHIDevice& device, UINT width, UINT height);
        void Release();

        // Back buffers
        bool InitializeBackBuffers(IRHIDevice& device, SwapChain& swapChain, UINT bufferCount);
        void ReleaseBackBuffers();
        // The frame's final colour target: the swap chain buffer, or the view output while one is
        // set (view framework V2, see ViewOutputTarget). Passes write here.
        CpuDescriptorHandle GetBackBufferRtv(UINT index) const;
        const Resource* GetBackBufferResource(UINT index) const;
        // Always the swap chain buffer (UI overlay, present, the boot frame).
        CpuDescriptorHandle GetSwapChainBufferRtv(UINT index) const;
        const Resource* GetSwapChainBufferResource(UINT index) const;
        void SetBackBufferOverride(const Resource* resource, CpuDescriptorHandle rtv)
        {
            m_backBufferOverride = resource;
            m_backBufferOverrideRtv = rtv;
        }
        bool HasBackBufferOverride() const { return m_backBufferOverride != nullptr; }

        // HDR scene color
        bool EnsureSceneColor(IRHIDevice& device, UINT width, UINT height);
        Resource& GetSceneColorTexture() { return m_sceneColor; }
        const Resource& GetSceneColorTexture() const { return m_sceneColor; }
        RhiTextureHandle GetSceneColorHandle() const { return m_sceneColorHandle; }
        CpuDescriptorHandle GetSceneColorRtv() const { return m_sceneColorRtv; }
        CpuDescriptorHandle GetSceneColorSrvCpu() const { return m_sceneColorSrvCpu; }
        GpuDescriptorHandle GetSceneColorSrv() const { return m_sceneColorSrv; }
        UINT GetSceneColorWidth() const { return m_sceneColorWidth; }
        UINT GetSceneColorHeight() const { return m_sceneColorHeight; }

        // Depth
        Resource& GetDepth() { return m_depth; }
        const Resource& GetDepth() const { return m_depth; }
        RhiTextureHandle GetDepthHandle() const { return m_depthHandle; }
        CpuDescriptorHandle GetDepthDsv() const;
        // D3D12_DSV_FLAG_READ_ONLY_DEPTH view of the same depth buffer.
        CpuDescriptorHandle GetDepthReadOnlyDsv() const;
        CpuDescriptorHandle GetDepthSrvCpu() const { return m_depthSrvCpu; }
        GpuDescriptorHandle GetDepthSrv() const { return m_depthSrv; }

        // GBuffer
        bool EnsureGBuffer(IRHIDevice& device, UINT width, UINT height);
        Resource& GetGBufferAlbedo()   { return m_gbufferAlbedo; }
        Resource& GetGBufferNormal()   { return m_gbufferNormal; }
        Resource& GetGBufferMaterial() { return m_gbufferMaterial; }
        Resource& GetGBufferEmissive() { return m_gbufferEmissive; }
        Resource& GetGBufferSpecularWorkflow() { return m_gbufferSpecularWorkflow; }
        RhiTextureHandle GetGBufferAlbedoHandle()   const { return m_gbufferAlbedoHandle; }
        RhiTextureHandle GetGBufferNormalHandle()   const { return m_gbufferNormalHandle; }
        RhiTextureHandle GetGBufferMaterialHandle() const { return m_gbufferMaterialHandle; }
        RhiTextureHandle GetGBufferEmissiveHandle() const { return m_gbufferEmissiveHandle; }
        RhiTextureHandle GetGBufferSpecularWorkflowHandle() const { return m_gbufferSpecularWorkflowHandle; }
        CpuDescriptorHandle GetGBufferAlbedoRtv()   const { return m_gbufferAlbedoRtv; }
        CpuDescriptorHandle GetGBufferNormalRtv()   const { return m_gbufferNormalRtv; }
        CpuDescriptorHandle GetGBufferMaterialRtv() const { return m_gbufferMaterialRtv; }
        CpuDescriptorHandle GetGBufferEmissiveRtv() const { return m_gbufferEmissiveRtv; }
        CpuDescriptorHandle GetGBufferSpecularWorkflowRtv() const { return m_gbufferSpecularWorkflowRtv; }
        GpuDescriptorHandle GetGBufferAlbedoSrv() const { return m_gbufferAlbedoSrv; }
        GpuDescriptorHandle GetGBufferNormalSrv() const { return m_gbufferNormalSrv; }
        GpuDescriptorHandle GetGBufferMaterialSrv() const { return m_gbufferMaterialSrv; }
        GpuDescriptorHandle GetGBufferEmissiveSrv() const { return m_gbufferEmissiveSrv; }
        GpuDescriptorHandle GetGBufferSpecularWorkflowSrv() const { return m_gbufferSpecularWorkflowSrv; }
        UINT GetGBufferWidth()  const { return m_gbufferWidth; }
        UINT GetGBufferHeight() const { return m_gbufferHeight; }

        // SSAO
        bool EnsureSSAO(IRHIDevice& device, UINT width, UINT height);
        Resource& GetSSAOTexture()     { return m_ssaoTexture; }
        Resource& GetSSAOBlurTexture() { return m_ssaoBlurTexture; }
        RhiTextureHandle GetSSAOHandle()     const { return m_ssaoTextureHandle; }
        RhiTextureHandle GetSSAOBlurHandle() const { return m_ssaoBlurTextureHandle; }
        CpuDescriptorHandle GetSSAORtv()        const { return m_ssaoRtvCpu; }
        CpuDescriptorHandle GetSSAOSrvCpu()     const { return m_ssaoSrvCpu; }
        GpuDescriptorHandle GetSSAOSrv()        const { return m_ssaoSrv; }
        CpuDescriptorHandle GetSSAOBlurRtv()    const { return m_ssaoBlurRtvCpu; }
        CpuDescriptorHandle GetSSAOBlurSrvCpu() const { return m_ssaoBlurSrvCpu; }
        GpuDescriptorHandle GetSSAOBlurSrv()    const { return m_ssaoBlurSrv; }
        // SSAO temporal accumulation: two RGBA16F targets (AO, distance to camera) used ping-pong.
        // Allocated on demand (SsaoStabilitySettings::temporal); EnsureSSAO's size change releases them.
        bool EnsureSSAOTemporal(IRHIDevice& device, UINT width, UINT height);
        bool HasSSAOTemporal() const { return m_ssaoTemporalTexture[0].IsValid() && m_ssaoTemporalTexture[1].IsValid(); }
        Resource& GetSSAOTemporalTexture(uint32_t i)           { return m_ssaoTemporalTexture[i & 1u]; }
        RhiTextureHandle GetSSAOTemporalHandle(uint32_t i) const { return m_ssaoTemporalTextureHandle[i & 1u]; }
        CpuDescriptorHandle GetSSAOTemporalRtv(uint32_t i) const { return m_ssaoTemporalRtvCpu[i & 1u]; }
        GpuDescriptorHandle GetSSAOTemporalSrv(uint32_t i) const { return m_ssaoTemporalSrv[i & 1u]; }
        // GTAO depth mip atlas (R32F, GetGtaoDepthMipAtlasSize of the SSAO size). Allocated on demand while GTAO
        // reads it; EnsureSSAO's size change releases it. Not graph-imported: SSAORenderPass moves it between
        // PIXEL_SHADER_RESOURCE and RENDER_TARGET itself and leaves it in PIXEL_SHADER_RESOURCE.
        bool EnsureSSAODepthMips(IRHIDevice& device, UINT width, UINT height);
        bool HasSSAODepthMips() const { return m_ssaoDepthMipsTexture.IsValid(); }
        Resource& GetSSAODepthMipsTexture()           { return m_ssaoDepthMipsTexture; }
        CpuDescriptorHandle GetSSAODepthMipsRtv() const { return m_ssaoDepthMipsRtvCpu; }
        GpuDescriptorHandle GetSSAODepthMipsSrv() const { return m_ssaoDepthMipsSrv; }
        UINT GetSSAOWidth()  const { return m_ssaoWidth; }
        UINT GetSSAOHeight() const { return m_ssaoHeight; }

        // SWRT shadow
        bool EnsureSWRTShadow(IRHIDevice& device, uint32_t size, bool& outCacheInvalidated);
        Resource& GetSWRTShadowTexture()          { return m_softwareDirectionalShadowTexture; }
        CpuDescriptorHandle GetSWRTShadowSrvCpu() const { return m_softwareDirectionalShadowSrvCpu; }
        GpuDescriptorHandle GetSWRTShadowSrv()    const { return m_softwareDirectionalShadowSrv; }
        uint32_t GetSWRTShadowMapSize()           const { return m_softwareDirectionalShadowMapSize; }

        // SWRT reflection
        bool EnsureSWRTReflection(IRHIDevice& device, uint32_t width, uint32_t height, bool& outCacheInvalidated);
        Resource& GetSWRTReflectionTexture()          { return m_softwareReflectionTexture; }
        CpuDescriptorHandle GetSWRTReflectionSrvCpu() const { return m_softwareReflectionSrvCpu; }
        GpuDescriptorHandle GetSWRTReflectionSrv()    const { return m_softwareReflectionSrv; }
        uint32_t GetSWRTReflectionWidth()  const { return m_softwareReflectionWidth; }
        uint32_t GetSWRTReflectionHeight() const { return m_softwareReflectionHeight; }

        // Screen-space reflection
        bool EnsureScreenSpaceReflection(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetSSRSceneColorCopyTexture()          { return m_ssrSceneColorCopyTexture; }
        RhiTextureHandle GetSSRSceneColorCopyHandle()    const { return m_ssrSceneColorCopyTextureHandle; }
        RhiTextureHandle GetSSRReflectionHandle()        const { return m_ssrReflectionTextureHandle; }
        CpuDescriptorHandle GetSSRSceneColorCopySrvCpu() const { return m_ssrSceneColorCopySrvCpu; }
        GpuDescriptorHandle GetSSRSceneColorCopySrv()    const { return m_ssrSceneColorCopySrv; }
        Resource& GetSSRReflectionTexture()              { return m_ssrReflectionTexture; }
        CpuDescriptorHandle GetSSRReflectionSrvCpu()     const { return m_ssrReflectionSrvCpu; }
        GpuDescriptorHandle GetSSRReflectionSrv()        const { return m_ssrReflectionSrv; }
        CpuDescriptorHandle GetSSRReflectionUavCpu()     const { return m_ssrReflectionUavCpu; }
        GpuDescriptorHandle GetSSRReflectionUav()        const { return m_ssrReflectionUav; }
        uint32_t GetSSRWidth()  const { return m_ssrWidth; }
        uint32_t GetSSRHeight() const { return m_ssrHeight; }

        // Transparent scene color copy
        bool EnsureTransparentSceneColorCopy(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetTransparentSceneColorCopyTexture()          { return m_transparentSceneColorCopyTexture; }
        CpuDescriptorHandle GetTransparentSceneColorCopySrvCpu() const { return m_transparentSceneColorCopySrvCpu; }
        GpuDescriptorHandle GetTransparentSceneColorCopySrv()    const { return m_transparentSceneColorCopySrv; }
        uint32_t GetTransparentSceneColorCopyWidth()  const { return m_transparentSceneColorCopyWidth; }
        uint32_t GetTransparentSceneColorCopyHeight() const { return m_transparentSceneColorCopyHeight; }

        // Current-frame HDR scene color copy for transparent transmission.
        bool EnsureTransmissionSceneColorCopy(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetTransmissionSceneColorCopyTexture()          { return m_transmissionSceneColorCopyTexture; }
        RhiTextureHandle GetTransmissionSceneColorCopyHandle()    const { return m_transmissionSceneColorCopyTextureHandle; }
        CpuDescriptorHandle GetTransmissionSceneColorCopySrvCpu() const { return m_transmissionSceneColorCopySrvCpu; }
        GpuDescriptorHandle GetTransmissionSceneColorCopySrv()    const { return m_transmissionSceneColorCopySrv; }
        uint32_t GetTransmissionSceneColorCopyWidth()  const { return m_transmissionSceneColorCopyWidth; }
        uint32_t GetTransmissionSceneColorCopyHeight() const { return m_transmissionSceneColorCopyHeight; }

        // Transparent backface camera distance for screen-space thickness estimation.
        bool EnsureTransparentBackfaceDistance(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetTransparentBackfaceDistanceTexture()          { return m_transparentBackfaceDistanceTexture; }
        RhiTextureHandle GetTransparentBackfaceDistanceHandle()    const { return m_transparentBackfaceDistanceTextureHandle; }
        CpuDescriptorHandle GetTransparentBackfaceDistanceRtv()    const { return m_transparentBackfaceDistanceRtv; }
        CpuDescriptorHandle GetTransparentBackfaceDistanceSrvCpu() const { return m_transparentBackfaceDistanceSrvCpu; }
        GpuDescriptorHandle GetTransparentBackfaceDistanceSrv()    const { return m_transparentBackfaceDistanceSrv; }
        uint32_t GetTransparentBackfaceDistanceWidth()  const { return m_transparentBackfaceDistanceWidth; }
        uint32_t GetTransparentBackfaceDistanceHeight() const { return m_transparentBackfaceDistanceHeight; }
        // Whitewater foam thickness (R16F, summed sprite coverage; FoamThicknessRenderPass). Allocated on demand.
        bool EnsureFoamThickness(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetFoamThicknessTexture()          { return m_foamThicknessTexture; }
        RhiTextureHandle GetFoamThicknessHandle()    const { return m_foamThicknessTextureHandle; }
        CpuDescriptorHandle GetFoamThicknessRtv()    const { return m_foamThicknessRtv; }
        GpuDescriptorHandle GetFoamThicknessSrv()    const { return m_foamThicknessSrv; }

        // Screen-space contact shadow mask (R8, ContactShadowMask/Blur passes): [0] raw, [1] horizontal blur, [2] final. Allocated on demand.
        static constexpr uint32_t CONTACT_SHADOW_TARGET_COUNT = 3;
        bool EnsureContactShadow(IRHIDevice& device, uint32_t width, uint32_t height);
        bool HasContactShadow() const { return m_contactShadowTexture[2].IsValid(); }
        Resource& GetContactShadowTexture(uint32_t i)          { return m_contactShadowTexture[i]; }
        RhiTextureHandle GetContactShadowHandle(uint32_t i)    const { return m_contactShadowTextureHandle[i]; }
        CpuDescriptorHandle GetContactShadowRtv(uint32_t i)    const { return m_contactShadowRtv[i]; }
        GpuDescriptorHandle GetContactShadowSrv(uint32_t i)    const { return m_contactShadowSrv[i]; }
        // Screen-space subsurface scattering (RGBA16F, DeferredLighting PSMainSubsurface -> SubsurfaceScattering
        // passes): [0] diffuse of Subsurface pixels (a = 1 marks them), [1] horizontal blur. Allocated on demand.
        static constexpr uint32_t SUBSURFACE_TARGET_COUNT = 2;
        bool EnsureSubsurface(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetSubsurfaceTexture(uint32_t i)             { return m_subsurfaceTexture[i]; }
        RhiTextureHandle GetSubsurfaceHandle(uint32_t i)       const { return m_subsurfaceTextureHandle[i]; }
        CpuDescriptorHandle GetSubsurfaceRtv(uint32_t i)       const { return m_subsurfaceRtv[i]; }
        GpuDescriptorHandle GetSubsurfaceSrv(uint32_t i)       const { return m_subsurfaceSrv[i]; }
        // Lightmap L2 screen resolve (RGBA8, LightmapResolveRenderPass -> DeferredLighting t28). Allocated on demand.
        bool EnsureLightmapScreen(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetLightmapScreenTexture()                   { return m_lightmapScreenTexture; }
        RhiTextureHandle GetLightmapScreenHandle()             const { return m_lightmapScreenTextureHandle; }
        CpuDescriptorHandle GetLightmapScreenRtv()             const { return m_lightmapScreenRtv; }
        GpuDescriptorHandle GetLightmapScreenSrv()             const { return m_lightmapScreenSrv; }

        // Weighted blended OIT buffers for transparent lighting.
        bool EnsureTransparentOit(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetTransparentOitAccumTexture()       { return m_transparentOitAccumTexture; }
        Resource& GetTransparentOitRevealageTexture()   { return m_transparentOitRevealageTexture; }
        RhiTextureHandle GetTransparentOitAccumHandle()     const { return m_transparentOitAccumTextureHandle; }
        RhiTextureHandle GetTransparentOitRevealageHandle() const { return m_transparentOitRevealageTextureHandle; }
        CpuDescriptorHandle GetTransparentOitAccumRtv() const { return m_transparentOitAccumRtv; }
        CpuDescriptorHandle GetTransparentOitRevealageRtv() const { return m_transparentOitRevealageRtv; }
        CpuDescriptorHandle GetTransparentOitAccumSrvCpu() const { return m_transparentOitAccumSrvCpu; }
        CpuDescriptorHandle GetTransparentOitRevealageSrvCpu() const { return m_transparentOitRevealageSrvCpu; }
        GpuDescriptorHandle GetTransparentOitAccumSrv() const { return m_transparentOitAccumSrv; }
        GpuDescriptorHandle GetTransparentOitRevealageSrv() const { return m_transparentOitRevealageSrv; }
        uint32_t GetTransparentOitWidth() const { return m_transparentOitWidth; }
        uint32_t GetTransparentOitHeight() const { return m_transparentOitHeight; }

        // SWRT ambient occlusion
        bool EnsureSWRTAmbientOcclusion(IRHIDevice& device, uint32_t width, uint32_t height, bool& outCacheInvalidated);
        Resource& GetSWRTAmbientOcclusionTexture()          { return m_softwareAmbientOcclusionTexture; }
        CpuDescriptorHandle GetSWRTAmbientOcclusionSrvCpu() const { return m_softwareAmbientOcclusionSrvCpu; }
        GpuDescriptorHandle GetSWRTAmbientOcclusionSrv()    const { return m_softwareAmbientOcclusionSrv; }
        uint32_t GetSWRTAmbientOcclusionWidth()  const { return m_softwareAmbientOcclusionWidth; }
        uint32_t GetSWRTAmbientOcclusionHeight() const { return m_softwareAmbientOcclusionHeight; }

        // ReSTIR shadow
        bool EnsureReSTIRShadow(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetReSTIRShadowTexture()          { return m_softwareShadowReSTIRTexture; }
        CpuDescriptorHandle GetReSTIRShadowSrvCpu() const { return m_softwareShadowReSTIRSrvCpu; }
        GpuDescriptorHandle GetReSTIRShadowSrv()    const { return m_softwareShadowReSTIRSrv; }
        uint32_t GetReSTIRShadowWidth()  const { return m_softwareShadowReSTIRWidth; }
        uint32_t GetReSTIRShadowHeight() const { return m_softwareShadowReSTIRHeight; }
        // ReSTIR GI output (RGBA16F: indirect irradiance E/pi, M), SWRTExecutor::ExecuteReSTIRGI.
        bool EnsureReSTIRGI(IRHIDevice& device, uint32_t width, uint32_t height);
        Resource& GetReSTIRGITexture()          { return m_restirGITexture; }
        GpuDescriptorHandle GetReSTIRGISrv()    const { return m_restirGISrv; }
        uint32_t GetReSTIRGIWidth()  const { return m_restirGIWidth; }
        uint32_t GetReSTIRGIHeight() const { return m_restirGIHeight; }

        // HW RT output
        bool EnsureRayTracingOutput(IRHIDevice& device, UINT width, UINT height);
        Resource& GetRayTracingOutput()           { return m_rayTracingOutput; }
        UINT GetRayTracingOutputWidth()  const { return m_rayTracingOutputWidth; }
        UINT GetRayTracingOutputHeight() const { return m_rayTracingOutputHeight; }

    private:
        // Depth resource + DSV heap + DSV view creation shared by Initialize and
        // OnResize (depth-SRV creation differs between the two and stays inline).
        bool CreateOrResizeDepthBuffer(IRHIDevice& device, UINT width, UINT height);

        // RHI-texture-with-D3D12-fallback creation, shared by EnsureSceneColor,
        // EnsureGBuffer and EnsureSSAO (RTV/SRV creation differs per caller and stays inline).
        static bool CreateCompatibleTexture(IRHIDevice& device,
                                             uint32_t width,
                                             uint32_t height,
                                             uint16_t arrayLayers,
                                             DXGI_FORMAT dxgiFormat,
                                             RhiFormat rhiFormat,
                                             RhiTextureUsageFlags usage,
                                             D3D12_RESOURCE_FLAGS dx12Flags,
                                             D3D12_RESOURCE_STATES initialDx12State,
                                             RhiResourceState initialRhiState,
                                             const D3D12_CLEAR_VALUE* clearValue,
                                             Resource& texture,
                                             RhiTextureHandle& textureHandle);
        static void ReleaseCompatibleRhiTexture(IRHIDevice& device, Resource& texture, RhiTextureHandle& textureHandle);

        // Back buffers
        std::vector<Resource> m_backBuffers;
        std::vector<CpuDescriptorHandle> m_backBufferRtvs;
        const Resource* m_backBufferOverride = nullptr;
        CpuDescriptorHandle m_backBufferOverrideRtv{};
        DescriptorHeap m_rtvHeap;

        Resource m_sceneColor;
        RhiTextureHandle m_sceneColorHandle{};
        DescriptorHeap m_sceneColorRtvHeap;
        CpuDescriptorHandle m_sceneColorRtv{};
        CpuDescriptorHandle m_sceneColorSrvCpu{};
        GpuDescriptorHandle m_sceneColorSrv{};
        UINT m_sceneColorWidth = 0;
        UINT m_sceneColorHeight = 0;

        // Depth
        Resource m_depth;
        RhiTextureHandle m_depthHandle{};
        DescriptorHeap m_dsvHeap;
        DescriptorHeap m_dsvReadOnlyHeap;
        CpuDescriptorHandle m_depthSrvCpu{};
        GpuDescriptorHandle m_depthSrv{};

        // SSAO
        Resource m_ssaoTexture;
        RhiTextureHandle m_ssaoTextureHandle{};
        DescriptorHeap m_ssaoRtvHeap;
        CpuDescriptorHandle m_ssaoRtvCpu{};
        CpuDescriptorHandle m_ssaoSrvCpu{};
        GpuDescriptorHandle m_ssaoSrv{};
        UINT m_ssaoWidth = 0;
        UINT m_ssaoHeight = 0;

        Resource m_ssaoBlurTexture;
        RhiTextureHandle m_ssaoBlurTextureHandle{};
        DescriptorHeap m_ssaoBlurRtvHeap;
        CpuDescriptorHandle m_ssaoBlurRtvCpu{};
        CpuDescriptorHandle m_ssaoBlurSrvCpu{};
        GpuDescriptorHandle m_ssaoBlurSrv{};

        Resource m_ssaoTemporalTexture[2];
        RhiTextureHandle m_ssaoTemporalTextureHandle[2]{};
        DescriptorHeap m_ssaoTemporalRtvHeap;
        CpuDescriptorHandle m_ssaoTemporalRtvCpu[2]{};
        CpuDescriptorHandle m_ssaoTemporalSrvCpu[2]{};
        GpuDescriptorHandle m_ssaoTemporalSrv[2]{};
        void ReleaseSSAOTemporal(IRHIDevice* device);

        Resource m_ssaoDepthMipsTexture;
        RhiTextureHandle m_ssaoDepthMipsTextureHandle{};
        DescriptorHeap m_ssaoDepthMipsRtvHeap;
        CpuDescriptorHandle m_ssaoDepthMipsRtvCpu{};
        CpuDescriptorHandle m_ssaoDepthMipsSrvCpu{};
        GpuDescriptorHandle m_ssaoDepthMipsSrv{};
        void ReleaseSSAODepthMips(IRHIDevice* device);

        // GBuffer
        Resource m_gbufferAlbedo, m_gbufferNormal, m_gbufferMaterial, m_gbufferEmissive, m_gbufferSpecularWorkflow;
        RhiTextureHandle m_gbufferAlbedoHandle{};
        RhiTextureHandle m_gbufferNormalHandle{};
        RhiTextureHandle m_gbufferMaterialHandle{};
        RhiTextureHandle m_gbufferEmissiveHandle{};
        RhiTextureHandle m_gbufferSpecularWorkflowHandle{};
        DescriptorHeap m_gbufferRtvHeap;
        CpuDescriptorHandle m_gbufferAlbedoRtv{}, m_gbufferNormalRtv{}, m_gbufferMaterialRtv{}, m_gbufferEmissiveRtv{}, m_gbufferSpecularWorkflowRtv{};
        CpuDescriptorHandle m_gbufferAlbedoSrvCpu{}, m_gbufferNormalSrvCpu{}, m_gbufferMaterialSrvCpu{}, m_gbufferEmissiveSrvCpu{}, m_gbufferSpecularWorkflowSrvCpu{};
        GpuDescriptorHandle m_gbufferAlbedoSrv{}, m_gbufferNormalSrv{}, m_gbufferMaterialSrv{}, m_gbufferEmissiveSrv{}, m_gbufferSpecularWorkflowSrv{};
        UINT m_gbufferWidth = 0u, m_gbufferHeight = 0u;

        // SWRT shadow
        Resource m_softwareDirectionalShadowTexture;
        RhiTextureHandle m_softwareDirectionalShadowTextureHandle{};
        CpuDescriptorHandle m_softwareDirectionalShadowSrvCpu{};
        GpuDescriptorHandle m_softwareDirectionalShadowSrv{};
        uint32_t m_softwareDirectionalShadowMapSize = 0;

        // SWRT reflection
        Resource m_softwareReflectionTexture;
        RhiTextureHandle m_softwareReflectionTextureHandle{};
        CpuDescriptorHandle m_softwareReflectionSrvCpu{};
        GpuDescriptorHandle m_softwareReflectionSrv{};
        uint32_t m_softwareReflectionWidth = 0, m_softwareReflectionHeight = 0;

        Resource m_ssrSceneColorCopyTexture;
        RhiTextureHandle m_ssrSceneColorCopyTextureHandle{};
        CpuDescriptorHandle m_ssrSceneColorCopySrvCpu{};
        GpuDescriptorHandle m_ssrSceneColorCopySrv{};
        Resource m_ssrReflectionTexture;
        RhiTextureHandle m_ssrReflectionTextureHandle{};
        CpuDescriptorHandle m_ssrReflectionSrvCpu{};
        GpuDescriptorHandle m_ssrReflectionSrv{};
        CpuDescriptorHandle m_ssrReflectionUavCpu{};
        GpuDescriptorHandle m_ssrReflectionUav{};
        uint32_t m_ssrWidth = 0, m_ssrHeight = 0;

        // SWRT ambient occlusion
        Resource m_softwareAmbientOcclusionTexture;
        RhiTextureHandle m_softwareAmbientOcclusionTextureHandle{};
        CpuDescriptorHandle m_softwareAmbientOcclusionSrvCpu{};
        GpuDescriptorHandle m_softwareAmbientOcclusionSrv{};
        uint32_t m_softwareAmbientOcclusionWidth = 0, m_softwareAmbientOcclusionHeight = 0;

        // Transparent scene color copy
        Resource m_transparentSceneColorCopyTexture;
        RhiTextureHandle m_transparentSceneColorCopyTextureHandle{};
        CpuDescriptorHandle m_transparentSceneColorCopySrvCpu{};
        GpuDescriptorHandle m_transparentSceneColorCopySrv{};
        uint32_t m_transparentSceneColorCopyWidth = 0, m_transparentSceneColorCopyHeight = 0;

        Resource m_transmissionSceneColorCopyTexture;
        RhiTextureHandle m_transmissionSceneColorCopyTextureHandle{};
        CpuDescriptorHandle m_transmissionSceneColorCopySrvCpu{};
        GpuDescriptorHandle m_transmissionSceneColorCopySrv{};
        uint32_t m_transmissionSceneColorCopyWidth = 0, m_transmissionSceneColorCopyHeight = 0;

        Resource m_transparentBackfaceDistanceTexture;
        RhiTextureHandle m_transparentBackfaceDistanceTextureHandle{};
        DescriptorHeap m_transparentBackfaceDistanceRtvHeap;
        CpuDescriptorHandle m_transparentBackfaceDistanceRtv{};
        CpuDescriptorHandle m_transparentBackfaceDistanceSrvCpu{};
        GpuDescriptorHandle m_transparentBackfaceDistanceSrv{};
        uint32_t m_transparentBackfaceDistanceWidth = 0, m_transparentBackfaceDistanceHeight = 0;
        Resource m_foamThicknessTexture;
        RhiTextureHandle m_foamThicknessTextureHandle{};
        DescriptorHeap m_foamThicknessRtvHeap;
        CpuDescriptorHandle m_foamThicknessRtv{};
        CpuDescriptorHandle m_foamThicknessSrvCpu{};
        GpuDescriptorHandle m_foamThicknessSrv{};
        uint32_t m_foamThicknessWidth = 0, m_foamThicknessHeight = 0;

        Resource m_contactShadowTexture[CONTACT_SHADOW_TARGET_COUNT];
        RhiTextureHandle m_contactShadowTextureHandle[CONTACT_SHADOW_TARGET_COUNT]{};
        DescriptorHeap m_contactShadowRtvHeap;
        CpuDescriptorHandle m_contactShadowRtv[CONTACT_SHADOW_TARGET_COUNT]{};
        CpuDescriptorHandle m_contactShadowSrvCpu[CONTACT_SHADOW_TARGET_COUNT]{};
        GpuDescriptorHandle m_contactShadowSrv[CONTACT_SHADOW_TARGET_COUNT]{};
        uint32_t m_contactShadowWidth = 0, m_contactShadowHeight = 0;

        Resource m_subsurfaceTexture[SUBSURFACE_TARGET_COUNT];
        RhiTextureHandle m_subsurfaceTextureHandle[SUBSURFACE_TARGET_COUNT]{};
        DescriptorHeap m_subsurfaceRtvHeap;
        CpuDescriptorHandle m_subsurfaceRtv[SUBSURFACE_TARGET_COUNT]{};
        CpuDescriptorHandle m_subsurfaceSrvCpu[SUBSURFACE_TARGET_COUNT]{};
        GpuDescriptorHandle m_subsurfaceSrv[SUBSURFACE_TARGET_COUNT]{};
        uint32_t m_subsurfaceWidth = 0, m_subsurfaceHeight = 0;

        Resource m_lightmapScreenTexture;
        RhiTextureHandle m_lightmapScreenTextureHandle{};
        DescriptorHeap m_lightmapScreenRtvHeap;
        CpuDescriptorHandle m_lightmapScreenRtv{};
        CpuDescriptorHandle m_lightmapScreenSrvCpu{};
        GpuDescriptorHandle m_lightmapScreenSrv{};
        uint32_t m_lightmapScreenWidth = 0, m_lightmapScreenHeight = 0;

        Resource m_transparentOitAccumTexture;
        Resource m_transparentOitRevealageTexture;
        RhiTextureHandle m_transparentOitAccumTextureHandle{};
        RhiTextureHandle m_transparentOitRevealageTextureHandle{};
        DescriptorHeap m_transparentOitAccumRtvHeap;
        DescriptorHeap m_transparentOitRevealageRtvHeap;
        CpuDescriptorHandle m_transparentOitAccumRtv{};
        CpuDescriptorHandle m_transparentOitRevealageRtv{};
        CpuDescriptorHandle m_transparentOitAccumSrvCpu{};
        CpuDescriptorHandle m_transparentOitRevealageSrvCpu{};
        GpuDescriptorHandle m_transparentOitAccumSrv{};
        GpuDescriptorHandle m_transparentOitRevealageSrv{};
        uint32_t m_transparentOitWidth = 0, m_transparentOitHeight = 0;

        // ReSTIR shadow
        Resource m_softwareShadowReSTIRTexture;
        RhiTextureHandle m_softwareShadowReSTIRTextureHandle{};
        CpuDescriptorHandle m_softwareShadowReSTIRSrvCpu{};
        GpuDescriptorHandle m_softwareShadowReSTIRSrv{};
        uint32_t m_softwareShadowReSTIRWidth = 0, m_softwareShadowReSTIRHeight = 0;
        Resource m_restirGITexture;
        RhiTextureHandle m_restirGITextureHandle{};
        CpuDescriptorHandle m_restirGISrvCpu{};
        GpuDescriptorHandle m_restirGISrv{};
        uint32_t m_restirGIWidth = 0, m_restirGIHeight = 0;

        // HW RT output
        Resource m_rayTracingOutput;
        RhiTextureHandle m_rayTracingOutputHandle{};
        UINT m_rayTracingOutputWidth = 0, m_rayTracingOutputHeight = 0;

        SrvAllocFn m_srvAllocFn;
        IRHIDevice* m_device = nullptr;
        bool m_initialized = false;
    };
}

namespace SasamiEngine::inline Renderer { using namespace Resources; }
