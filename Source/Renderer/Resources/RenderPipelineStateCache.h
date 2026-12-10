#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/RHI/RhiTypes.h"
#include "NativeTools/Compile/Shader/ShaderBlobCache.h"
#include "d3dx12.h"

namespace SasamiEngine::inline Renderer::Resources
{
    // Common per-PSO defaults shared by every graphics PSO desc in this cache
    // (SampleMask/PrimitiveTopologyType/SampleDesc.Count are identical everywhere;
    // only the topology occasionally differs between triangle and patch pipelines).
    inline void ApplyCommonPsoDefaults(D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
        D3D12_PRIMITIVE_TOPOLOGY_TYPE topology = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE)
    {
        desc.SampleMask = UINT_MAX;
        desc.PrimitiveTopologyType = topology;
        desc.SampleDesc.Count = 1;
    }

    // Linear-filter, wrap-addressed static sampler shared by the opaque/gbuffer
    // and mesh-shader root signatures (identical field values in both).
    inline D3D12_STATIC_SAMPLER_DESC MakeLinearWrapSampler(
        UINT shaderRegister = 0, UINT registerSpace = 0,
        D3D12_SHADER_VISIBILITY visibility = D3D12_SHADER_VISIBILITY_PIXEL)
    {
        D3D12_STATIC_SAMPLER_DESC sampler = {};
        // Anisotropic filtering keeps grazing-angle surfaces (roads, walls seen at
        // shallow angles) sharp across the mip chain instead of blurring/aliasing.
        // MaxAnisotropy must be set whenever D3D12_FILTER_ANISOTROPIC is used; 8x is
        // a good quality/cost tradeoff.
        sampler.Filter = D3D12_FILTER_ANISOTROPIC;
        sampler.MaxAnisotropy = 8;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
        sampler.ShaderRegister = shaderRegister;
        sampler.RegisterSpace = registerSpace;
        sampler.ShaderVisibility = visibility;
        // A zero-initialised D3D12_STATIC_SAMPLER_DESC leaves MaxLOD at 0, which clamps
        // every fetch to mip 0 and makes an uploaded mip chain inert -- minified surfaces
        // then sample the full-resolution image and alias. Open the range explicitly.
        sampler.MinLOD = 0.0f;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        return sampler;
    }

    // Point-filter, clamp-addressed static sampler shared by the SSAO and
    // SSAO-blur root signatures (identical field values in both).
    inline D3D12_STATIC_SAMPLER_DESC MakePointClampSampler(
        UINT shaderRegister = 0, UINT registerSpace = 0,
        D3D12_SHADER_VISIBILITY visibility = D3D12_SHADER_VISIBILITY_PIXEL)
    {
        D3D12_STATIC_SAMPLER_DESC sampler = {};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ShaderRegister = shaderRegister;
        sampler.RegisterSpace = registerSpace;
        sampler.ShaderVisibility = visibility;
        return sampler;
    }

    // Root parameter indices of the per-item material bindings the static-mesh draw callback sets
    // (RendererDrawCallbacks.cpp). The main layout (forward transparent, toon outline) and the smaller
    // GBuffer-fill layout hold the same registers at different indices. lightCb (b1) is bound by the pass.
    struct MaterialBindingSlots
    {
        uint32_t albedo;     // t0
        uint32_t cameraCb;   // b0, per-draw CameraCB
        uint32_t lightCb;    // b1, LightCB
        uint32_t occlusion;  // t7
        uint32_t normal;     // t17
        uint32_t emissive;   // t18
        uint32_t faceShadow; // t19
    };
    inline constexpr MaterialBindingSlots MAIN_MATERIAL_SLOTS{ 0, 2, 3, 6, 16, 17, 18 };
    inline constexpr MaterialBindingSlots GBUFFER_MATERIAL_SLOTS{ 0, 1, 2, 3, 4, 5, 6 };
    inline constexpr uint32_t GBUFFER_BINDING_COUNT = 7;

    // Rasterizer cull mode selectable at run time for the vertex-path opaque GBuffer PSOs and the
    // plain depth-only shadow PSOs (`render.cull`, A/B measurement). None is the long-standing
    // default: every mesh draws both faces and the GBuffer PS flips the normal of back faces.
    // Front faces are clockwise on screen (D3D default, FrontCounterClockwise = FALSE).
    // Material: back-face cull single-sided materials only; doubleSided and alpha-mask (MASK)
    // materials keep drawing both faces. The draw loops switch PSO per item (Get*For below).
    enum class RasterCullSelection : uint32_t
    {
        None,
        Back,
        Front,
        Material,
    };

    class RenderPipelineStateCache
    {
    public:
        bool Initialize(GraphicsDevice& device);

        // Not covered: alpha-mask (MASK) shadow casters, tessellation, the mesh-shader / cluster
        // paths, transparent and toon/wireframe overlays -- they keep their own cull mode.
        void SetGBufferCull(RasterCullSelection cull) { m_gbufferCull = cull; }
        void SetShadowCull(RasterCullSelection cull) { m_shadowCull = cull; }
        RasterCullSelection GetGBufferCull() const { return m_gbufferCull; }
        RasterCullSelection GetShadowCull() const { return m_shadowCull; }

        // Per-item PSO for the Material mode: twoSided items get the cull-none base, the rest the
        // back variant. In the other modes these equal the plain getters.
        RhiPipelineHandle GetGBufferPipelineFor(bool twoSided) { return SelectCullFor(m_gbufferPipeline, m_gbufferCullVariants, m_gbufferCull, twoSided); }

        // Depth prepass (`render.prepass`): depth-only PSO and the EQUAL-test / no-write GBuffer
        // PSO, with the same cull selection as the GBuffer. Available() is false if either failed.
        void SetDepthPrepass(bool enable) { m_depthPrepass = enable; }
        bool GetDepthPrepass() const { return m_depthPrepass; }
        bool IsDepthPrepassAvailable() const { return m_gbufferPrepassPipeline.IsValid() && m_gbufferEqualPipeline.IsValid(); }
        RhiPipelineHandle GetGBufferPrepassPipelineFor(bool twoSided) { return SelectCullFor(m_gbufferPrepassPipeline, m_gbufferPrepassCullVariants, m_gbufferCull, twoSided); }
        RhiPipelineHandle GetGBufferEqualPipelineFor(bool twoSided) { return SelectCullFor(m_gbufferEqualPipeline, m_gbufferEqualCullVariants, m_gbufferCull, twoSided); }
        RhiPipelineHandle GetSkinnedGBufferPipelineFor(bool twoSided) { return SelectCullFor(m_skinnedGBufferPipeline, m_skinnedGBufferCullVariants, m_gbufferCull, twoSided); }
        ID3D12PipelineState* GetShadowPipelineStateFor(bool d16, bool twoSided)
        {
            return d16 ? SelectCullFor(m_shadowD16PipelineState, m_shadowD16CullVariants, m_shadowCull, twoSided)
                       : SelectCullFor(m_shadowPipelineState, m_shadowCullVariants, m_shadowCull, twoSided);
        }
        ID3D12PipelineState* GetSkinnedShadowPipelineStateFor(bool d16, bool twoSided)
        {
            return d16 ? SelectCullFor(m_skinnedShadowD16PipelineState, m_skinnedShadowD16CullVariants, m_shadowCull, twoSided)
                       : SelectCullFor(m_skinnedShadowPipelineState, m_skinnedShadowCullVariants, m_shadowCull, twoSided);
        }

        inline RhiPipelineHandle GetGBufferPipeline() { return SelectCull(m_gbufferPipeline, m_gbufferCullVariants, m_gbufferCull); }
        inline RhiPipelineHandle GetToonOutlinePipeline() const { return m_toonOutlinePipeline; }
        inline RhiPipelineHandle GetWireframePipeline() const { return m_wireframePipeline; }
        inline PipelineState& GetDeferredDecalPipelineState() { return m_deferredDecalPipelineState; }
        inline RhiPipelineHandle GetDeferredLightingPipeline() const { return m_deferredLightingPipeline; }
        inline RhiPipelineHandle GetDeferredLightingSubsurfacePipeline() const { return m_deferredLightingSubsurfacePipeline; }
        inline RhiPipelineHandle GetGBufferDebugPipeline() const { return m_gbufferDebugPipeline; }
        inline PipelineState& GetTransparentOitPipelineState() { return m_transparentOitPipelineState; }
        inline RhiPipelineHandle GetTransparentOitCompositePipeline() const { return m_transparentOitCompositePipeline; }
        inline RhiPipelineHandle GetTransparentBackfaceDistancePipeline() const { return m_transparentBackfaceDistancePipeline; }
        inline ID3D12PipelineState* GetShadowPipelineState() { return SelectCull(m_shadowPipelineState, m_shadowCullVariants, m_shadowCull); }
        // D16_UNORM DSV 版(スポット/ポイントライトの512x512シャドウマップ用)。DSVFormat 以外は GetShadowPipelineState() と同一。
        inline ID3D12PipelineState* GetShadowD16PipelineState() { return SelectCull(m_shadowD16PipelineState, m_shadowD16CullVariants, m_shadowCull); }
        inline ID3D12PipelineState* GetShadowVsmPipelineState() const { return m_shadowVsmPipelineState; }
        // glTF alphaMode MASK casters: full G-Buffer VS + ShadowAlphaMask_PS (alpha test). D16 = spot/point maps.
        inline ID3D12PipelineState* GetShadowAlphaMaskPipelineState() { return m_shadowAlphaMaskPipelineState; }
        inline ID3D12PipelineState* GetShadowAlphaMaskD16PipelineState() { return m_shadowAlphaMaskD16PipelineState; }
        inline ID3D12PipelineState* GetShadowVsmBlurHPipelineState() const { return m_vsmBlurHPso; }
        inline ID3D12PipelineState* GetShadowVsmBlurVPipelineState() const { return m_vsmBlurVPso; }
        inline ID3D12RootSignature* GetShadowVsmBlurRootSignature() const { return m_vsmBlurRootSignature; }
        inline RhiPipelineHandle GetTessellationGBufferPipeline() const { return m_tessGBufferPipeline; }
        inline RhiPipelineHandle GetTessellationGBufferWireframePipeline() const { return m_tessGBufferWireframePipeline; }
        // Patch-colour debug PSO (5 GBuffer RTVs) for the deferred pass.
        inline RhiPipelineHandle GetTessellationGBufferDebugPipeline() const { return m_tessGBufferDebugPipeline; }
        inline ID3D12PipelineState* GetTessellationShadowPipelineState() const { return m_tessShadowPipelineState; }
        // D16_UNORM DSV 版(スポット/ポイントライトの512x512シャドウマップ用)。DSVFormat とラスタ以外は GetTessellationShadowPipelineState() と同一。
        inline ID3D12PipelineState* GetTessellationShadowD16PipelineState() const { return m_tessShadowD16PipelineState; }
        // Backward compatibility: default skybox pipeline is HDR path.
        inline RhiPipelineHandle GetSkyboxPipeline() const { return m_skyboxHdrPipeline; }
        inline RhiPipelineHandle GetSkyboxHdrPipeline() const { return m_skyboxHdrPipeline; }
        inline RhiPipelineHandle GetSkyboxLdrPipeline() const { return m_skyboxLdrPipeline; }
        inline ID3D12PipelineState* GetSsaoPipelineState() const { return m_ssaoPipelineState; }
        inline ID3D12PipelineState* GetSsaoBlurPipelineState() const { return m_ssaoBlurPipelineState; }
        inline ID3D12PipelineState* GetSsaoTemporalPipelineState() const { return m_ssaoTemporalPipelineState; }
        inline ID3D12PipelineState* GetSsaoDepthMipsPipelineState() const { return m_ssaoDepthMipsPipelineState; }
        inline ID3D12PipelineState* GetContactShadowMaskPipelineState() const { return m_contactShadowMaskPipelineState; }
        inline ID3D12PipelineState* GetContactShadowBlurHPipelineState() const { return m_contactShadowBlurHPipelineState; }
        inline ID3D12PipelineState* GetContactShadowBlurVPipelineState() const { return m_contactShadowBlurVPipelineState; }
        inline ID3D12PipelineState* GetToonEdgePipelineState() const { return m_toonEdgePipelineState; }
        inline ID3D12PipelineState* GetSubsurfaceBlurHPipelineState() const { return m_subsurfaceBlurHPipelineState; }
        inline ID3D12PipelineState* GetSubsurfaceBlurVPipelineState() const { return m_subsurfaceBlurVPipelineState; }
        inline RhiPipelineHandle GetProceduralSkyPipeline() const { return m_proceduralSkyPipeline; }
        inline RhiPipelineHandle GetRayMarchPipeline() const { return m_rayMarchPipeline; }
        inline RhiPipelineHandle GetVolumetricCloudPipeline() const { return m_volumetricCloudPipeline; }
        inline ID3D12PipelineState* GetSwrtReflectionCompositePipelineState() const { return m_swrtReflectionCompositePipelineState; }
        inline ID3D12PipelineState* GetScreenSpaceReflectionPipelineState() const { return m_screenSpaceReflectionPipelineState; }
        inline ID3D12PipelineState* GetToneMapPipelineState() const { return m_toneMapPipelineState; }
        // Same ToneMap_PS.hlsl, bound only when the swap chain is actually running HDR10
        // (Renderer::m_hdrOutputActive): its RTVFormats[0] is DXGI_FORMAT_R10G10B10A2_UNORM
        // instead of R8G8B8A8_UNORM, matching the HDR10 swap chain's backbuffer format -- a
        // graphics PSO's declared RTV formats must exactly match the RTV actually bound at Draw.
        inline ID3D12PipelineState* GetToneMapHdr10PipelineState() const { return m_toneMapHdr10PipelineState; }
        inline ID3D12PipelineState* GetFxaaPipelineState() const { return m_fxaaPipelineState; }
        inline ID3D12PipelineState* GetBloomDownsamplePipelineState() const { return m_bloomDownsamplePipelineState; }
        inline ID3D12PipelineState* GetBloomUpsamplePipelineState() const { return m_bloomUpsamplePipelineState; }
        inline ID3D12PipelineState* GetAutoExposureMeterPipelineState() const { return m_autoExposureMeterPipelineState; }
        inline ID3D12PipelineState* GetLightShaftPipelineState() const { return m_lightShaftPipelineState; }
        inline ID3D12PipelineState* GetLensFlarePipelineState() const { return m_lensFlarePipelineState; }
        inline ID3D12PipelineState* GetLensFlareRayTracedPipelineState() const { return m_lensFlareRayTracedPipelineState; }
        inline ID3D12PipelineState* GetFxaaHdr10PipelineState() const { return m_fxaaHdr10PipelineState; }
        inline ID3D12PipelineState* GetWatercolorPipelineState() const { return m_watercolorPipelineState; }
        inline ID3D12PipelineState* GetDepthSplitPipelineState() const { return m_depthSplitPipelineState; }
        inline ID3D12PipelineState* GetMotionVectorPipelineState() const { return m_motionVectorPipelineState; }
        inline ID3D12PipelineState* GetLightShaftHdr10PipelineState() const { return m_lightShaftHdr10PipelineState; }
        inline ID3D12PipelineState* GetLensFlareHdr10PipelineState() const { return m_lensFlareHdr10PipelineState; }
        inline ID3D12PipelineState* GetLensFlareRayTracedHdr10PipelineState() const { return m_lensFlareRayTracedHdr10PipelineState; }
        // Main / skinned layouts (created through IRhiDevice): the Layout getters are encoder-bindable
        // handles, the RootSignature getters the same objects for the raw D3D12 command-list paths.
        inline RhiPipelineLayoutHandle GetRootLayout() const { return m_rootLayout; }
        inline ID3D12RootSignature* GetRootSignature() const { return reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(m_rootLayout.id)); }
        // GBuffer-fill layout (vertex and tessellation GBuffer PSOs; indices GBUFFER_MATERIAL_SLOTS).
        inline RhiPipelineLayoutHandle GetGBufferLayout() const { return m_gbufferLayout; }
        inline ID3D12RootSignature* GetGBufferRootSignature() const { return reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(m_gbufferLayout.id)); }
        inline RhiPipelineLayoutHandle GetDeferredLightingLayout() const { return m_deferredLightingLayout; }
        inline RhiPipelineLayoutHandle GetRayMarchLayout() const { return m_rayMarchLayout; }
        inline RhiPipelineLayoutHandle GetVolumetricCloudLayout() const { return m_volumetricCloudLayout; }
        inline ID3D12RootSignature* GetSsaoRootSignature() const { return m_ssaoRootSignature; }
        inline ID3D12RootSignature* GetSsaoBlurRootSignature() const { return m_ssaoBlurRootSignature; }
        inline ID3D12RootSignature* GetContactShadowRootSignature() const { return m_contactShadowRootSignature; }
        inline ID3D12RootSignature* GetSubsurfaceRootSignature() const { return m_subsurfaceRootSignature; }
        inline ID3D12RootSignature* GetVolumetricFogRootSignature() const { return m_volumetricFogRootSignature; }
        inline ID3D12PipelineState* GetVolumetricFogPipelineState() const { return m_volumetricFogPipelineState; }
        // AP-1: shares the VolumetricFog root signature.
        inline ID3D12PipelineState* GetAerialPerspectivePipelineState() const { return m_aerialPerspectivePipelineState; }
        inline ID3D12PipelineState* GetVolumetricFogInjectPipelineState() const { return m_volumetricFogInjectPipelineState; }
        inline ID3D12RootSignature* GetScreenSpaceReflectionRootSignature() const { return m_screenSpaceReflectionRootSignature; }

        // Mesh shader pipeline (AS + MS + PS). Available only on DX12 Ultimate hardware.
        // Returns a null PipelineState if mesh shaders are not supported.
        // Cull follows `render.cull gbuffer`; Material keeps cull none (the indirect path draws every
        // instance in one ExecuteIndirect) and relies on per-cluster cone culling instead.
        inline PipelineState& GetMeshShaderPipelineState()  { return SelectCull(m_meshShaderPipelineState, m_meshShaderCullVariants, m_gbufferCull); }
        inline PipelineState& GetMeshShaderShadowPipelineState()  { return m_meshShaderShadowPipelineState; }
        inline RootSignature& GetMeshShaderRootSignature()  { return m_meshShaderRootSignature; }
        // GPU-generated terrain (ProceduralMeshlet_AS/MS + MeshShaderGBuffer_PS) on the mesh-shader
        // root signature, cull none. Null when mesh shaders are unsupported or the shaders failed.
        inline PipelineState& GetProceduralMeshletPipelineState()  { return m_proceduralMeshletPipelineState; }
        // Phong tessellation on the mesh-shader pipeline (render.tessellation 2, PhongTessMeshlet_AS/MS +
        // MeshShaderGBuffer_PS), same root signature and state. Null when unsupported or the shaders failed.
        inline PipelineState& GetPhongTessMeshletPipelineState()  { return m_phongTessMeshletPipelineState; }

        // Bindless root signature + depth-only mesh-shader PSO for the indirect (GPU-driven)
        // cluster shadow dispatch. No AS: the visible cluster list is produced by a separate
        // compute cull pass. Returns a null PipelineState if mesh shaders are not supported.
        inline RootSignature& GetClusterIndirectRootSignature()  { return m_clusterIndirectRootSignature; }
        inline PipelineState& GetClusterIndirectShadowPipelineState()  { return m_clusterIndirectShadowPipelineState; }

        // Bindless root signature + GBuffer mesh-shader PSO (MS + PS) for the indirect main-view
        // cluster dispatch. Differs from the shadow one by a PIXEL-visible material-table SRV and
        // a static sampler. Returns a null PipelineState if mesh shaders are not supported.
        inline RootSignature& GetClusterIndirectGBufferRootSignature()  { return m_clusterIndirectGBufferRootSignature; }
        inline PipelineState& GetClusterIndirectGBufferPipelineState()  { return SelectCull(m_clusterIndirectGBufferPipelineState, m_clusterIndirectGBufferCullVariants, m_gbufferCull); }

        // Skinned mesh pipelines (GPU skinning with bone matrix CB at b3 / root param [14])
        inline RhiPipelineHandle GetSkinnedGBufferPipeline()       { return SelectCull(m_skinnedGBufferPipeline, m_skinnedGBufferCullVariants, m_gbufferCull); }
        // Currently unused; reserved for future sorted forward transparency.
        inline PipelineState& GetSkinnedTransparentPipelineState() { return m_skinnedTransparentPipelineState; }
        inline PipelineState& GetSkinnedTransparentOitPipelineState() { return m_skinnedTransparentOitPipelineState; }
        inline RhiPipelineHandle GetSkinnedTransparentBackfaceDistancePipeline() const { return m_skinnedTransparentBackfaceDistancePipeline; }
        inline ID3D12PipelineState* GetSkinnedShadowPipelineState()      { return SelectCull(m_skinnedShadowPipelineState, m_skinnedShadowCullVariants, m_shadowCull); }
        // D16_UNORM DSV 版(スポット/ポイントライトの512x512シャドウマップ用)。DSVFormat 以外は GetSkinnedShadowPipelineState() と同一。
        inline ID3D12PipelineState* GetSkinnedShadowD16PipelineState()   { return SelectCull(m_skinnedShadowD16PipelineState, m_skinnedShadowD16CullVariants, m_shadowCull); }
        inline ID3D12PipelineState* GetSkinnedShadowAlphaMaskPipelineState()    { return m_skinnedShadowAlphaMaskPipelineState; }
        inline ID3D12PipelineState* GetSkinnedShadowAlphaMaskD16PipelineState() { return m_skinnedShadowAlphaMaskD16PipelineState; }
        // Inverted-hull outline for skinned meshes (ToonOutlineSkinned_VS + ToonOutline_PS, skinned root signature).
        inline RhiPipelineHandle GetSkinnedToonOutlinePipeline() const { return m_skinnedToonOutlinePipeline; }
        inline RhiPipelineLayoutHandle GetSkinnedRootLayout() const { return m_skinnedRootLayout; }
        inline ID3D12RootSignature* GetSkinnedRootSignature() const { return reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(m_skinnedRootLayout.id)); }

        // Convert D3D12 wrapper objects to backend-opaque RHI handles.
        // The id field stores the raw COM pointer; valid only within the same D3D12 device lifetime.
        static RhiPipelineHandle       MakePipelineHandle(const PipelineState& pso);
        static RhiPipelineLayoutHandle MakeLayoutHandle(const RootSignature& sig);
        static RhiDescriptorHeapHandle MakeDescriptorHeapHandle(const DescriptorHeap& heap);

    private:
        bool InitializeMeshShaderPipeline(GraphicsDevice& device, const std::string& shaderModel);
        bool InitializeEffectPipelines(GraphicsDevice& device, const std::string& vertexProfile, const std::string& pixelProfile);
        bool InitializeSsaoPipelines(GraphicsDevice& device, const std::string& vertexProfile, const std::string& pixelProfile);
        bool InitializeContactShadowPipelines(GraphicsDevice& device, const std::string& vertexProfile, const std::string& pixelProfile);
        bool InitializeSubsurfacePipelines(GraphicsDevice& device, const std::string& vertexProfile, const std::string& pixelProfile);
        bool InitializeVolumetricFogPipeline(GraphicsDevice& device, const std::string& vertexProfile, const std::string& pixelProfile);
        bool InitializeScreenSpaceReflectionPipeline(GraphicsDevice& device, const std::string& computeProfile);

        // Bundles the PSO building blocks that Initialize() assembles on its own stack
        // (root params/samplers/base descs/blend/rasterizer states) which
        // InitializeSkinnedPipelines() reuses. Members are references into
        // Initialize()'s local variables and are only valid for the duration of the
        // single InitializeSkinnedPipelines() call made from within Initialize().
        struct SkinnedPipelineInputs
        {
            const RhiBindingRangeDesc (&bindings)[19];
            const RhiStaticSamplerDesc (&staticSamplers)[2];
            const std::string& vertexProfile;
            const D3D12_GRAPHICS_PIPELINE_STATE_DESC& psoDesc;
            const RhiGraphicsPipelineDesc& gbufferDesc;
            const D3D12_BLEND_DESC& transparentBlend;
            const D3D12_BLEND_DESC& oitBlend;
            const ComPtr<ID3DBlob>& forwardColorOnlyPS;
            const ComPtr<ID3DBlob>& transparentOitPS;
            const ComPtr<ID3DBlob>& transparentBackfaceDistancePS;
            const RhiRasterStateDesc& shadowRaster;
            const RhiRasterStateDesc& pointSpotShadowRaster;
            const ComPtr<ID3DBlob>& shadowAlphaMaskPS;
            const ComPtr<ID3DBlob>& toonOutlinePS;
        };
        bool InitializeSkinnedPipelines(GraphicsDevice& device, const SkinnedPipelineInputs& inputs);

        // variants[0] = cull back, [1] = cull front; a variant that failed to build falls back to the
        // cull-none base. State is an owned PipelineState or a pointer borrowed from IRhiDevice.
        static bool IsBuilt(const PipelineState& state) { return state.Get() != nullptr; }
        static bool IsBuilt(ID3D12PipelineState* state) { return state != nullptr; }
        static bool IsBuilt(RhiPipelineHandle state) { return state.IsValid(); }
        template <typename State>
        static State& SelectCull(State& base, State (&variants)[2], RasterCullSelection cull)
        {
            // Material mode binds the base for the pass; the draw loop switches per item.
            if (cull == RasterCullSelection::None || cull == RasterCullSelection::Material) {
                return base;
            }
            State& variant = variants[cull == RasterCullSelection::Back ? 0 : 1];
            return IsBuilt(variant) ? variant : base;
        }
        template <typename State>
        static State& SelectCullFor(State& base, State (&variants)[2], RasterCullSelection cull, bool twoSided)
        {
            if (cull == RasterCullSelection::Material) {
                return (twoSided || !IsBuilt(variants[0])) ? base : variants[0];
            }
            return SelectCull(base, variants, cull);
        }
        // IRhiDevice pipeline for the raw D3D12 command-list passes: the device owns it, outBorrowed
        // gets its bindable ID3D12PipelineState*. Logs and returns false on failure.
        static bool CreateBorrowedPipeline(GraphicsDevice& device, const char* label,
                                           const RhiGraphicsPipelineDesc& desc, ID3D12PipelineState*& outBorrowed);
        // Back / front variants of `desc` through CreateBorrowedPipeline; a failed one stays nullptr.
        static void CreateBorrowedCullVariants(GraphicsDevice& device, const char* label,
                                               const RhiGraphicsPipelineDesc& desc, ID3D12PipelineState* (&variants)[2]);
        // IRhiDevice pipeline for the encoder passes: outBindable gets the encoder-bindable handle.
        // Logs and returns false on failure.
        static bool CreateBindablePipeline(GraphicsDevice& device, const char* label,
                                           const RhiGraphicsPipelineDesc& desc, RhiPipelineHandle& outBindable);
        // Back / front variants of `desc` through CreateBindablePipeline; a failed one stays invalid.
        static void CreateBindableCullVariants(GraphicsDevice& device, const char* label,
                                               const RhiGraphicsPipelineDesc& desc, RhiPipelineHandle (&variants)[2]);

        RasterCullSelection m_gbufferCull = RasterCullSelection::None;
        RasterCullSelection m_shadowCull = RasterCullSelection::None;
        bool m_depthPrepass = false;
        PipelineState m_meshShaderCullVariants[2];
        PipelineState m_clusterIndirectGBufferCullVariants[2];
        // Vertex-path GBuffer, prepass and EQUAL pipelines are created through IRhiDevice;
        // encoder-bindable handles (an invalid variant falls back to its cull-none base).
        RhiPipelineHandle m_gbufferPipeline{};
        RhiPipelineHandle m_gbufferPrepassPipeline{};
        RhiPipelineHandle m_gbufferEqualPipeline{};
        RhiPipelineHandle m_gbufferPrepassCullVariants[2]{};
        RhiPipelineHandle m_gbufferEqualCullVariants[2]{};
        RhiPipelineHandle m_gbufferCullVariants[2]{};
        RhiPipelineHandle m_skinnedGBufferCullVariants[2]{};
        // Borrowed from IRhiDevice, like the shadow bases below.
        ID3D12PipelineState* m_shadowCullVariants[2] = {};
        ID3D12PipelineState* m_shadowD16CullVariants[2] = {};
        ID3D12PipelineState* m_skinnedShadowCullVariants[2] = {};
        ID3D12PipelineState* m_skinnedShadowD16CullVariants[2] = {};

        // Toon outline / wireframe are created through IRhiDevice; encoder-bindable handles.
        RhiPipelineHandle m_toonOutlinePipeline{};
        RhiPipelineHandle m_wireframePipeline{};
        PipelineState m_deferredDecalPipelineState;
        // DeferredLighting / GBufferDebug are created through IRhiDevice; the device owns them, these are
        // the encoder-bindable handles (m_deferredLightingLayout below is their layout).
        RhiPipelineHandle m_deferredLightingPipeline{};
        // PSMainSubsurface: SceneColor + "SubsurfaceDiffuse" (render.sss on, final lit view).
        RhiPipelineHandle m_deferredLightingSubsurfacePipeline{};
        RhiPipelineHandle m_gbufferDebugPipeline{};
        PipelineState m_transparentOitPipelineState;
        // OIT composite / backface distance are created through IRhiDevice; encoder-bindable handles.
        RhiPipelineHandle m_transparentOitCompositePipeline{};
        RhiPipelineHandle m_transparentBackfaceDistancePipeline{};
        // Depth-only D32 / D16, VSM and alpha-mask shadow PSOs are created through IRhiDevice; borrowed pointers.
        ID3D12PipelineState* m_shadowPipelineState = nullptr;
        ID3D12PipelineState* m_shadowD16PipelineState = nullptr;
        ID3D12PipelineState* m_shadowVsmPipelineState = nullptr;
        ID3D12PipelineState* m_shadowAlphaMaskPipelineState = nullptr;
        ID3D12PipelineState* m_shadowAlphaMaskD16PipelineState = nullptr;
        // Borrowed from IRhiDevice (VSM blur compute layout and pipelines).
        ID3D12PipelineState* m_vsmBlurHPso = nullptr;
        ID3D12PipelineState* m_vsmBlurVPso = nullptr;
        ID3D12RootSignature* m_vsmBlurRootSignature = nullptr;
        // Tessellation GBuffer (plain / wireframe / patch colours) are created through IRhiDevice;
        // encoder-bindable handles. The tessellation shadow PSOs are borrowed pointers.
        RhiPipelineHandle m_tessGBufferPipeline{};
        RhiPipelineHandle m_tessGBufferWireframePipeline{};
        RhiPipelineHandle m_tessGBufferDebugPipeline{};
        ID3D12PipelineState* m_tessShadowPipelineState = nullptr;
        ID3D12PipelineState* m_tessShadowD16PipelineState = nullptr;
        // Skybox HDR / LDR and procedural sky are created through IRhiDevice; encoder-bindable handles.
        RhiPipelineHandle m_skyboxHdrPipeline{};
        RhiPipelineHandle m_skyboxLdrPipeline{};
        RhiPipelineHandle m_proceduralSkyPipeline{};
        // SSAO objects are created through IRhiDevice; the device owns them, these are borrowed pointers.
        ID3D12PipelineState* m_ssaoPipelineState = nullptr;
        ID3D12PipelineState* m_ssaoBlurPipelineState = nullptr;
        ID3D12PipelineState* m_ssaoTemporalPipelineState = nullptr;
        ID3D12PipelineState* m_ssaoDepthMipsPipelineState = nullptr;
        // Contact shadow / toon edge objects are created through IRhiDevice; these are borrowed pointers.
        ID3D12PipelineState* m_contactShadowMaskPipelineState = nullptr;
        ID3D12PipelineState* m_contactShadowBlurHPipelineState = nullptr;
        ID3D12PipelineState* m_contactShadowBlurVPipelineState = nullptr;
        ID3D12PipelineState* m_toonEdgePipelineState = nullptr;
        ID3D12PipelineState* m_subsurfaceBlurHPipelineState = nullptr;
        ID3D12PipelineState* m_subsurfaceBlurVPipelineState = nullptr;
        // RayMarch / VolumetricCloud are created through IRhiDevice; the device owns them, these are
        // the encoder-bindable handles.
        RhiPipelineHandle m_rayMarchPipeline{};
        RhiPipelineHandle m_volumetricCloudPipeline{};
        RhiPipelineLayoutHandle m_rayMarchLayout{};
        RhiPipelineLayoutHandle m_volumetricCloudLayout{};
        ID3D12PipelineState* m_swrtReflectionCompositePipelineState = nullptr;
        // Created through IRhiDevice (CreateRhiComputePipeline); the device owns it, this is a borrowed pointer.
        ID3D12PipelineState* m_screenSpaceReflectionPipelineState = nullptr;
        ID3D12PipelineState* m_toneMapPipelineState = nullptr;
        ID3D12PipelineState* m_toneMapHdr10PipelineState = nullptr;
        ID3D12PipelineState* m_fxaaPipelineState = nullptr;
        ID3D12PipelineState* m_bloomDownsamplePipelineState = nullptr;
        ID3D12PipelineState* m_bloomUpsamplePipelineState = nullptr;
        ID3D12PipelineState* m_autoExposureMeterPipelineState = nullptr;
        ID3D12PipelineState* m_lightShaftPipelineState = nullptr;
        ID3D12PipelineState* m_lensFlarePipelineState = nullptr;
        ID3D12PipelineState* m_lensFlareRayTracedPipelineState = nullptr;
        ID3D12PipelineState* m_fxaaHdr10PipelineState = nullptr;
        ID3D12PipelineState* m_watercolorPipelineState = nullptr;
        ID3D12PipelineState* m_depthSplitPipelineState = nullptr;
        ID3D12PipelineState* m_motionVectorPipelineState = nullptr;
        ID3D12PipelineState* m_lightShaftHdr10PipelineState = nullptr;
        ID3D12PipelineState* m_lensFlareHdr10PipelineState = nullptr;
        ID3D12PipelineState* m_lensFlareRayTracedHdr10PipelineState = nullptr;
        RhiPipelineLayoutHandle m_rootLayout{};
        RhiPipelineLayoutHandle m_gbufferLayout{};
        RhiPipelineLayoutHandle m_deferredLightingLayout{};
        // Volumetric fog / aerial perspective objects are created through IRhiDevice; these are borrowed pointers.
        ID3D12RootSignature* m_volumetricFogRootSignature = nullptr;
        ID3D12PipelineState* m_volumetricFogPipelineState = nullptr;
        ID3D12PipelineState* m_aerialPerspectivePipelineState = nullptr;
        ID3D12PipelineState* m_volumetricFogInjectPipelineState = nullptr;
        ID3D12RootSignature* m_ssaoRootSignature = nullptr;
        ID3D12RootSignature* m_ssaoBlurRootSignature = nullptr;
        ID3D12RootSignature* m_contactShadowRootSignature = nullptr;
        ID3D12RootSignature* m_subsurfaceRootSignature = nullptr;
        // Created through IRhiDevice (CreateRhiPipelineLayout); the device owns it, this is a borrowed pointer.
        ID3D12RootSignature* m_screenSpaceReflectionRootSignature = nullptr;
        PipelineState m_meshShaderPipelineState;
        PipelineState m_meshShaderShadowPipelineState;
        RootSignature m_meshShaderRootSignature;
        PipelineState m_proceduralMeshletPipelineState;
        PipelineState m_phongTessMeshletPipelineState;
        RootSignature m_clusterIndirectRootSignature;
        PipelineState m_clusterIndirectShadowPipelineState;
        RootSignature m_clusterIndirectGBufferRootSignature;
        PipelineState m_clusterIndirectGBufferPipelineState;
        // Skinned GBuffer is created through IRhiDevice; encoder-bindable handle like m_gbufferPipeline.
        RhiPipelineHandle m_skinnedGBufferPipeline{};
        PipelineState m_skinnedTransparentPipelineState;
        PipelineState m_skinnedTransparentOitPipelineState;
        // Skinned backface distance and toon outline are created through IRhiDevice (encoder-bindable handles).
        RhiPipelineHandle m_skinnedTransparentBackfaceDistancePipeline{};
        RhiPipelineHandle m_skinnedToonOutlinePipeline{};
        // Skinned shadow pipelines are created through IRhiDevice; borrowed like the static shadow ones.
        ID3D12PipelineState* m_skinnedShadowPipelineState = nullptr;
        ID3D12PipelineState* m_skinnedShadowD16PipelineState = nullptr;
        ID3D12PipelineState* m_skinnedShadowAlphaMaskPipelineState = nullptr;
        ID3D12PipelineState* m_skinnedShadowAlphaMaskD16PipelineState = nullptr;
        RhiPipelineLayoutHandle m_skinnedRootLayout{};

        // Memoizes shader blobs across the main array loop and the sub-init
        // functions below so each (source, entry, target) resolves once per run.
        ShaderBlobCache m_shaderBlobCache;
    };
}

namespace SasamiEngine::inline Renderer { using namespace Resources; }
