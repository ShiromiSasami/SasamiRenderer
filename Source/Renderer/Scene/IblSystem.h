#pragma once

#include "Renderer/Graphics/GeneratedIblData.h"

#include "Renderer/RHI/GraphicsDevice.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace SasamiEngine::Renderer::Scene
{
    //
    // IblSystem
    // Image-Based Lighting resource management: irradiance cubemap, prefilter cubemap,
    // BRDF LUT, and diffuse SH coefficients.
    //
    // Owned by Skybox, which feeds it equirect environment data.
    // Consumers (LightSystem, DeferredLightingRenderPass, SWRT) access IBL via Skybox getter shims.
    //
    class IblSystem
    {
    public:
        using AllocateSrvRangeCallback = std::function<bool(UINT count,
                                                             CpuDescriptorHandle& outCpu,
                                                             GpuDescriptorHandle& outGpu)>;

        using GeneratedIblData = Renderer::Graphics::GeneratedIblData;

        // Pure-CPU IBL generation from equirect pixels (no device access) -- callable
        // from a JobSystem worker so the multi-second generation never blocks a frame.
        static bool GenerateHdrIblData(const std::vector<float>& equirectPixels,
                                       UINT equirectWidth,
                                       UINT equirectHeight,
                                       GeneratedIblData& outData);

        // Stores worker-generated IBL data; the next EnsureTexturesUploaded() uploads it
        // directly instead of regenerating on the frame thread. Re-arms the upload flags
        // so a previously uploaded fallback gets replaced.
        void AdoptPregeneratedIblData(GeneratedIblData&& data);

        // Stage TD-2: points the IBL table at cubes generated on the GPU every frame (AtmosphereSkyGenerator)
        // instead of uploaded ones; both must be R16G16B16A16_FLOAT cubes (6-slice arrays) that stay alive and
        // readable while used. Builds the BRDF LUT on the CPU first if none exists yet. Diffuse SH is turned
        // off, so the deferred lighting reads the irradiance cube. The CPU prefilter cache (SWRT) is not
        // refreshed. Call after the GPU is idle: the descriptors are rewritten in place.
        bool AdoptExternalCubes(CommandList* cmdList, Resource& irradiance, Resource& prefilter, UINT prefilterMipLevels);

        bool Initialize(IRHIDevice& device, const AllocateSrvRangeCallback& allocateSrvRange);
        void Shutdown();
        void Reset();

        // Called by Skybox once EnsureHdrEnvironmentLoaded() succeeds.
        // Generates IBL textures and uploads them to the GPU on next EnsureTexturesUploaded().
        void EnsureTexturesUploaded(CommandList* cmdList,
                                    bool equirectLoaded,
                                    const std::vector<float>& equirectPixels,
                                    UINT equirectWidth,
                                    UINT equirectHeight);

        // Moves out the upload heaps of the last upload (irradiance, prefilter, BRDF LUT), plus the
        // textures and uploads of a failed generated upload. They must stay alive until the command
        // list the copies were recorded into has run on the GPU.
        void TakeTransientUploads(std::vector<Resource>& out);

        // State queries (forwarded through Skybox shims to callers)
        bool IsUploaded() const { return m_iblUploaded; }
        bool HasUploadAttempted() const { return m_iblUploadAttempted; }

        // Lighting accessors
        bool IsEnabled() const { return m_iblEnabled; }
        float GetPrefilterMaxMip() const { return m_iblPrefilterMaxMip; }
        GpuDescriptorHandle GetSrvTable() const { return m_iblSrv; }
        // GPU handle for the second slot of the IBL table (prefiltered cube + BRDF LUT), t17-t18.
        GpuDescriptorHandle GetSpecularSrvTable() const { return m_iblSpecularSrv; }
        ID3D12Resource* GetPrefilterResource() const {
            if (m_externalPrefilter) return m_externalPrefilter->Get();
            if (m_iblPrefilterCompat) return m_iblPrefilterCompat->Get();
            return m_iblPrefilterTexture.Get();
        }
        bool HasDiffuseShCoefficients() const { return m_diffuseShValid; }
        const float (*GetDiffuseShCoefficients() const)[3] { return m_diffuseSh; }

        // CPU-side caches for SWRT / DXR
        bool HasCpuPrefilterData() const { return !m_cpuPrefilterSubresources.empty(); }
        const std::vector<std::vector<float>>& GetCpuPrefilterSubresources() const { return m_cpuPrefilterSubresources; }
        UINT GetCpuPrefilterBaseSize() const { return m_cpuPrefilterBaseSize; }
        UINT GetCpuPrefilterMipLevels() const { return m_cpuPrefilterMipLevels; }
        const std::vector<float>& GetCpuBrdfLutPixels() const { return m_cpuBrdfLutPixels; }
        UINT GetCpuBrdfLutWidth() const { return m_cpuBrdfLutWidth; }
        UINT GetCpuBrdfLutHeight() const { return m_cpuBrdfLutHeight; }

    private:
        bool UploadGeneratedIblTextures(CommandList* cmdList, const GeneratedIblData& data);
        bool UploadFallbackIblTextures(CommandList* cmdList);
        // Before Reset() after a failed generated upload: copies already recorded into cmdList still
        // read the uploads and write the textures, so they go to m_retiredResources.
        void RetireRecordedUploadResources();
        void PublishIblSrvs(DXGI_FORMAT cubeFormat, DXGI_FORMAT brdfFormat, UINT prefilterMipLevels);
        void ApplyIblMetadata(bool enabled, float prefilterMaxMip,
                               bool shValid, const float (*diffuseSh)[3]);

        IRHIDevice* m_device = nullptr;

        CpuDescriptorHandle m_iblSrvCpu{};
        GpuDescriptorHandle m_iblSrv{};
        GpuDescriptorHandle m_iblSpecularSrv{};

        Resource m_iblIrradianceTexture;
        Resource m_iblIrradianceUpload;
        Resource m_iblPrefilterTexture;
        Resource m_iblPrefilterUpload;
        Resource m_iblBrdfLutTexture;
        Resource m_iblBrdfLutUpload;

        RhiTextureHandle m_iblIrradianceHandle{};
        Resource*        m_iblIrradianceCompat = nullptr;
        RhiTextureHandle m_iblPrefilterHandle{};
        Resource*        m_iblPrefilterCompat  = nullptr;
        RhiTextureHandle m_iblBrdfLutHandle{};
        Resource*        m_iblBrdfLutCompat    = nullptr;
        // Set by AdoptExternalCubes; not owned.
        Resource*        m_externalPrefilter   = nullptr;

        bool  m_iblUploaded        = false;
        bool  m_iblUploadAttempted = false;
        bool  m_iblEnabled         = false;
        float m_iblPrefilterMaxMip = 0.0f;
        bool  m_diffuseShValid     = false;
        float m_diffuseSh[9][3]    = {};

        // Handed out by the next TakeTransientUploads (see RetireRecordedUploadResources).
        std::vector<Resource> m_retiredResources;

        // Worker-generated data waiting for its GPU upload (see AdoptPregeneratedIblData).
        std::unique_ptr<GeneratedIblData> m_pregenerated;

        std::vector<std::vector<float>> m_cpuPrefilterSubresources;
        std::vector<float>              m_cpuBrdfLutPixels;
        UINT m_cpuPrefilterBaseSize  = 0;
        UINT m_cpuPrefilterMipLevels = 0;
        UINT m_cpuBrdfLutWidth       = 0;
        UINT m_cpuBrdfLutHeight      = 0;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Scene; }
