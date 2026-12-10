#pragma once

#include "Renderer/Effects/StylizedSettings.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Scene/AtmosphereSkyGenerator.h"
#include "Renderer/Scene/IblSystem.h"
#include "Renderer/Scene/RenderLightProxy.h"
#include "Renderer/Scene/SkyCubemapGenerator.h"
#include "Renderer/Settings/RendererEnums.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Scene
{
    class Skybox
    {
    public:
        using SkyboxLoadFormat = RendererEnums::SkyboxLoadFormat;

        using AllocateSrvRangeCallback = std::function<bool(UINT count,
                                                            CpuDescriptorHandle& outCpu,
                                                            GpuDescriptorHandle& outGpu)>;
        using PushCameraCbCallback = std::function<D3D12_GPU_VIRTUAL_ADDRESS(const float mvp[16],
                                                                              const float world[16],
                                                                              const float extra0[4],
                                                                              const float extra1[4],
                                                                              const float extra2[4],
                                                                              const float extra3[4],
                                                                              const float extra4[4],
                                                                              const float extra5[4])>;

        // srvHeap is the shader-visible CBV/SRV/UAV heap backing allocateSrvRange. The GPU
        // cubemap generator must bind it before dispatching: EnsureTexturesUploaded runs
        // right after the frame command list is reset, when no heap is bound yet.
        // Minimal setup for the native (non-D3D12) backends, which never reach the full
        // Initialize below. Only records the device so the RHI-side environment cubemap can be
        // built later.
        void InitializeNativeOnly(IRHIDevice& device);

        bool Initialize(IRHIDevice& device,
                        const AllocateSrvRangeCallback& allocateSrvRange,
                        DescriptorHeap* srvHeap = nullptr);
        void Shutdown();

        void SetHdrEquirectData(std::vector<float> pixels, UINT width, UINT height);
        void SetLdrEquirectData(std::vector<uint8_t> pixels, UINT width, UINT height);
        void SetLdrCubemapFaceData(std::vector<std::vector<uint8_t>> facePixels, UINT width, UINT height);
        void SetLoadFormat(SkyboxLoadFormat format) { m_skyboxLoadFormat = format; }
        SkyboxLoadFormat GetLoadFormat() const { return m_skyboxLoadFormat; }

        // Worker-pregenerated IBL data (see IblSystem::AdoptPregeneratedIblData).
        void AdoptPregeneratedIblData(IblSystem::GeneratedIblData&& data);

        void RefreshEnvironmentAssets();

        // Stage TD-2: while enabled, the sky cube and the IBL come from AtmosphereSkyGenerator, recorded every
        // frame by RecordAtmosphereSky (EnvironmentManager then skips the upload path). The generator and its
        // ~70 MB of textures are created on the first enable. Turning it off leaves the old textures reset;
        // the caller (Renderer::SetAtmosphereSky) waits for the GPU and refreshes the environment first.
        void SetAtmosphereSky(const AtmosphereSkySettings& settings);
        const AtmosphereSkySettings& GetAtmosphereSky() const { return m_atmosphereSettings; }
        // True when this frame's sky and IBL come from the atmosphere.
        bool RecordAtmosphereSky(CommandList* cmdList);
        AtmosphereSkyStats GetAtmosphereSkyStats() const;
        // AP-1: camera of the aerial perspective volume built by the next RecordAtmosphereSky, and its result.
        void SetAerialPerspectiveCamera(const AerialPerspectiveCamera& camera) { m_atmosphereGenerator.SetAerialCamera(camera); }
        // True when this frame's RecordAtmosphereSky built the volume (atmosphere on and the camera enabled).
        bool IsAerialPerspectiveReady() const
        {
            return m_atmosphereSettings.enabled && m_atmosphereGenerator.IsReady() && m_atmosphereGenerator.IsAerialVolumeReady();
        }
        GpuDescriptorHandle GetAerialPerspectiveSrv() const { return m_atmosphereGenerator.GetAerialVolumeSrv(); }
        // Stage TD-3e: real stars for the per-pixel field (BuildBrightStarGrid output), bound at t17 of the skybox
        // draw while AtmosphereSkySettings::starCatalog is on. Replacing it is not synchronised with the GPU:
        // the caller (Renderer::SetSkyStarCatalog) waits first. Empty data removes it.
        bool SetStarCatalog(const std::vector<float>& packed);
        bool HasStarCatalog() const { return m_starCatalogElements > 0; }
        void WriteStarCatalogSrv(ID3D12Resource* buffer, UINT elements);

        void EnsureSkyboxTextureUploaded(CommandList* cmdList);
        void EnsureIblTexturesUploaded(CommandList* cmdList);
        // Moves out the staging resources the two calls above recorded copies from (sky cube, GPU
        // generator equirect, IBL). They must stay alive until that command list has run on the GPU;
        // the caller retires them behind a queue fence (Renderer::RetireFrameEnvironmentUploads).
        void TakeTransientUploads(std::vector<Resource>& out);

        void Render(IRhiCommandEncoder* enc,
                    RenderPipelineStateCache& pipelineStateCache,
                    DescriptorHeap& srvHeap,
                    const Viewport& viewport,
                    const Rect& scissorRect,
                    const float cameraPV[16],
                    const float cameraPos[3],
                    const RenderDirectionalLight& directionalLight,
                    const PushCameraCbCallback& pushCameraCb) const;

        bool IsSkyboxTextureUploaded() const { return m_skyboxTextureUploaded; }
        // Shader-visible SRV of the cubemap the Skybox pass draws (valid once IsSkyboxTextureUploaded()).
        GpuDescriptorHandle GetSkyboxSrv() const { return m_skyboxSrv; }
        bool HasSkyboxUploadAttempted() const { return m_skyboxUploadAttempted; }
        bool IsSkyboxVBValid() const { return m_skyboxVbBinding.buffer.IsValid() || m_skyboxVB.IsValid(); }
        const RhiVertexBufferBinding& GetSkyboxVBBinding() const { return m_skyboxVbBinding; }
        VertexBufferView GetSkyboxVBV() const { return m_skyboxVBV; }
        bool IsIblUploaded() const { return m_iblSystem.IsUploaded(); }
        bool HasIblUploadAttempted() const { return m_iblSystem.HasUploadAttempted(); }

        bool IsIblEnabled() const { return m_iblSystem.IsEnabled(); }
        float GetIblPrefilterMaxMip() const { return m_iblSystem.GetPrefilterMaxMip(); }
        GpuDescriptorHandle GetIblSrvTable() const { return m_iblSystem.GetSrvTable(); }
        GpuDescriptorHandle GetIblSpecularSrvTable() const { return m_iblSystem.GetSpecularSrvTable(); }
        ID3D12Resource* GetIblPrefilterResource() const { return m_iblSystem.GetPrefilterResource(); }
        bool HasDiffuseShCoefficients() const { return m_iblSystem.HasDiffuseShCoefficients(); }
        const float (*GetDiffuseShCoefficients() const)[3] { return m_iblSystem.GetDiffuseShCoefficients(); }
        bool HasCpuPrefilterData() const { return m_iblSystem.HasCpuPrefilterData(); }
        const std::vector<std::vector<float>>& GetCpuPrefilterSubresources() const { return m_iblSystem.GetCpuPrefilterSubresources(); }
        UINT GetCpuPrefilterBaseSize() const { return m_iblSystem.GetCpuPrefilterBaseSize(); }
        UINT GetCpuPrefilterMipLevels() const { return m_iblSystem.GetCpuPrefilterMipLevels(); }
        const std::vector<float>& GetCpuBrdfLutPixels() const { return m_iblSystem.GetCpuBrdfLutPixels(); }
        UINT GetCpuBrdfLutWidth() const { return m_iblSystem.GetCpuBrdfLutWidth(); }
        UINT GetCpuBrdfLutHeight() const { return m_iblSystem.GetCpuBrdfLutHeight(); }
        bool IsDirectionalLightMarkerEnabled() const { return m_directionalLightMarkerEnabled; }
        void SetDirectionalLightMarkerEnabled(bool enabled) { m_directionalLightMarkerEnabled = enabled; }
        float GetDirectionalLightMarkerAngularRadius() const { return m_directionalLightMarkerAngularRadius; }
        float GetDirectionalLightMarkerHaloAngularRadius() const { return m_directionalLightMarkerHaloAngularRadius; }
        float GetDirectionalLightMarkerBrightness() const { return m_directionalLightMarkerBrightness; }
        void SetDirectionalLightMarkerAngularRadius(float radians);
        // Read by the HDR skybox shader only (the LDR panorama / cube-face path and ProceduralSky ignore it).
        const Effects::SkyGradientSettings& GetSkyGradient() const { return m_skyGradient; }
        void SetSkyGradient(const Effects::SkyGradientSettings& settings) { m_skyGradient = settings; }

        // Builds (once) an RHI cube texture of the HDR sky for the native backend paths, which cannot
        // use m_skyboxTexture because that lives in a D3D12 descriptor heap. Returns {} when there is
        // no HDR source loaded or the backend cannot create cube textures. Callers on the D3D12 path
        // never need this, so nothing is built unless someone asks.
        RhiTextureHandle EnsureNativeEnvironmentCubemap();
        RhiTextureHandle GetNativeEnvironmentCubemap() const { return m_nativeEnvCubemap; }

        // Opaque per-backend descriptor handle for the native environment cubemap, or 0 when there is
        // none. Same shape as the per-draw albedo handle: the backend resolves it to its own descriptor.
        uint64_t GetNativeEnvironmentCubemapSrv() const { return m_nativeEnvCubemapSrv; }

        // Low-resolution (32^2) counterpart of the above, built in the same pass. Sampling the full
        // 1024^2 environment cube along the surface normal reads like a mirror, not diffuse ambient;
        // this smaller cube is coarse enough to approximate an irradiance term without a real
        // cosine convolution.
        uint64_t GetNativeAmbientCubemapSrv() const { return m_nativeAmbientCubemapSrv; }

    private:
        enum class SourceType
        {
            None = 0,
            HdrRgbFloat = 1,
            LdrRgba8 = 2,
            LdrCubemapFaces = 3,
        };

        bool InitializeGeometry();
        bool EnsureHdrEnvironmentLoaded();
        // The loaded equirect: the HDR source itself when it came straight from SetHdrEquirectData
        // (no second ~96 MB copy of a 4K map), else the converted copy in m_hdrEquirectPixels.
        const std::vector<float>& HdrEquirectPixels() const
        {
            return m_hdrEquirectSharesSource ? m_sourceHdrRgb : m_hdrEquirectPixels;
        }
        // Called before a setter replaces m_sourceHdrRgb: hands the source to m_hdrEquirectPixels so
        // the loaded equirect stays consistent with m_hdrEquirectWidth/Height until the next refresh.
        void DetachHdrEquirectFromSource();
        void ResetSkyboxResources();
        void ResetIblResources();
        bool UploadHdrSkyboxTexture(CommandList* cmdList);
        bool UploadLdrCubemapTexture(CommandList* cmdList);
        bool UploadFallbackSkyboxTexture(CommandList* cmdList);
        void PublishSkyboxSrv(DXGI_FORMAT format);

        // Shared by EnsureNativeEnvironmentCubemap for both the full-resolution and the low-resolution
        // ambient cube: converts the already-loaded HDR equirect (HdrEquirectPixels()) to faceSize^2
        // faces, packs them to half float, uploads a TextureCube through the RHI and publishes an SRV
        // into outCubemapSrv. Only the face size differs between the two callers, so the float->half
        // conversion, size validation and SRV creation live here once instead of twice.
        RhiTextureHandle BuildNativeCubemap(uint32_t faceSize, uint64_t& outCubemapSrv);

        IRHIDevice* m_device = nullptr;

        CpuDescriptorHandle m_skyboxSrvCpu{};
        GpuDescriptorHandle m_skyboxSrv{};
        IblSystem m_iblSystem;

        SourceType m_sourceType = SourceType::None;
        UINT m_sourceWidth = 0;
        UINT m_sourceHeight = 0;
        std::vector<float> m_sourceHdrRgb;
        std::vector<uint8_t> m_sourceLdrRgba8;
        std::vector<std::vector<uint8_t>> m_sourceCubemapFaceRgba8;

        Resource m_skyboxTexture;
        Resource m_skyboxTextureUpload;
        SkyCubemapGenerator m_cubemapGenerator;
        AllocateSrvRangeCallback m_srvAlloc;
        DescriptorHeap* m_srvHeap = nullptr;
        std::string m_computeProfile;

        AtmosphereSkyGenerator m_atmosphereGenerator;
        AtmosphereSkySettings m_atmosphereSettings;
        bool m_atmosphereInitTried = false;
        Resource m_starCatalogBuffer;             // upload heap, read in place by the pixel shader
        CpuDescriptorHandle m_starCatalogSrvCpu{};
        GpuDescriptorHandle m_starCatalogSrv{};
        uint32_t m_starCatalogElements = 0;
        bool m_atmosphereActive = false;   // the published sky/IBL views point at the generator's cubes
        bool m_gpuCubemapGenerationFailed = false;
        bool m_skyboxTextureUploaded = false;
        bool m_skyboxUploadAttempted = false;
        bool m_skyboxTextureIsHdr = false;

        bool m_hdrEquirectLoaded = false;
        bool m_hdrEquirectTried = false;
        UINT m_hdrEquirectWidth = 0;
        UINT m_hdrEquirectHeight = 0;
        // Filled only for LDR input (converted to linear float) or after DetachHdrEquirectFromSource.
        std::vector<float> m_hdrEquirectPixels;
        bool m_hdrEquirectSharesSource = false;

        RhiTextureHandle m_nativeEnvCubemap{};
        bool m_nativeEnvCubemapTried = false;
        uint64_t m_nativeEnvCubemapSrv = 0;

        // Built alongside m_nativeEnvCubemap in the same EnsureNativeEnvironmentCubemap call (guarded
        // by the same m_nativeEnvCubemapTried latch), just at a much smaller face size.
        RhiTextureHandle m_nativeAmbientCubemap{};
        uint64_t m_nativeAmbientCubemapSrv = 0;

        SkyboxLoadFormat m_skyboxLoadFormat = SkyboxLoadFormat::Auto;
        bool m_directionalLightMarkerEnabled = true;
        float m_directionalLightMarkerAngularRadius = 0.02f;
        float m_directionalLightMarkerHaloAngularRadius = 0.08f;
        float m_directionalLightMarkerBrightness = 1.0f;
        Effects::SkyGradientSettings m_skyGradient{};

        Resource m_skyboxVB;
        VertexBufferView m_skyboxVBV{};
        RhiBufferHandle m_skyboxRhiVB{};
        RhiVertexBufferBinding m_skyboxVbBinding{};
    };
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
