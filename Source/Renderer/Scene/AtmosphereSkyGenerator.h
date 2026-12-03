#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/ShaderBlobCache.h"
#include "Renderer/Scene/AtmosphereSkySettings.h"

#include <functional>
#include <string>

namespace SasamiEngine::Renderer::Scene
{
    // Stage TD-2: records the per-frame atmosphere (see AtmosphereSkySettings) into the frame's command list:
    //   1. transmittance LUT + multiple-scattering LUT, only when mieScale / groundAlbedo changed
    //   2. sky-view LUT (sun + moon), upper hemisphere only, absolute world azimuth (two lights, so not sun-relative)
    //   3. sky cube mip 0 from the sky-view LUT (+ stars, + ground below the horizon), then its mip chain
    //   4. irradiance cube (16^2) and GGX prefilter cube (64^2, kPrefilterMips mips) from the sky cube
    //   4b. (AP-1) the aerial perspective froxel volume (kAerialSize^3, RGB in-scatter / A mean transmittance)
    //      for the camera given to SetAerialCamera, while that camera is enabled
    //   5. (TD-3) mean luminance of the upper hemisphere of the sky cube into a 16-byte buffer, copied to a
    //      readback ring of kMeanReadbackSlots and read kMeanReadLag records later (no fence check, like the
    //      other readback rings; that kMeanReadLag records always suffice is assumed, not verified)
    // All outputs are left in PIXEL | NON_PIXEL shader-resource state. One shared root signature for every kernel:
    //   root 0 = 32 root constants at b0 (AtmosphereConstants, Shaders/Compute/Sky/AtmosphereCommon.hlsli)
    //   root 1 = SRV table t0..t3: transmittance LUT, multiple-scattering LUT, sky-view LUT, sky cube (TextureCube, all mips)
    //   root 2 = UAV table u0 (one descriptor: the kernel's output)
    //   root 3 = SRV table t4 (one descriptor: the downsample source, Texture2DArray of one sky-cube mip)
    //   s0 = linear clamp static sampler
    // Hillaire 2020 / UE SkyAtmosphere time-slice the cube convolution over frames; here everything runs
    // every frame because the whole chain is small (see AGENTS.md for the measured cost).
    // AP-1: the camera the aerial perspective volume is built for (world basis, as in CameraState).
    struct AerialPerspectiveCamera
    {
        bool enabled = false;
        float forward[3] = { 0.0f, 0.0f, 1.0f };
        float right[3] = { 1.0f, 0.0f, 0.0f };
        float up[3] = { 0.0f, 1.0f, 0.0f };
        float tanHalfFovY = 0.577350269f;
        float aspectRatio = 1.0f;
        float maxKm = 32.0f;   // atmosphere distance of the last slice
    };

    class AtmosphereSkyGenerator
    {
    public:
        using SrvAllocFn = std::function<bool(UINT count, CpuDescriptorHandle&, GpuDescriptorHandle&)>;

        static constexpr UINT kTransmittanceWidth = 256;
        static constexpr UINT kTransmittanceHeight = 64;
        static constexpr UINT kMultiScatteringSize = 32;
        static constexpr UINT kSkyViewWidth = 256;
        static constexpr UINT kSkyViewHeight = 128;
        static constexpr UINT kSkyFaceSize = 1024;
        static constexpr UINT kSkyMips = 11;          // 1024 -> 1
        static constexpr UINT kIrradianceFaceSize = 16;
        static constexpr UINT kPrefilterFaceSize = 64;
        static constexpr UINT kPrefilterMips = 4;     // same as IblSystem's CPU prefilter (roughness = mip / 3)
        static constexpr UINT kMeanReadbackSlots = 4;
        static constexpr UINT kMeanReadLag = 3;
        static constexpr UINT kAerialSize = 32;       // froxel columns per axis and depth slices (Hillaire 2020)

        // srvHeap: the shader-visible heap behind srvAlloc; bound before the dispatches.
        bool Initialize(IRHIDevice& device, const std::string& computeProfile, SrvAllocFn srvAlloc, DescriptorHeap* srvHeap);
        bool IsReady() const { return m_ready; }

        // Records the whole chain. False (and nothing recorded) when not ready.
        bool Record(CommandList* cmdList, const AtmosphereSkySettings& settings);

        Resource& GetSkyCube() { return m_skyCube; }
        Resource& GetIrradianceCube() { return m_irradianceCube; }
        Resource& GetPrefilterCube() { return m_prefilterCube; }
        uint32_t GetRecordedFrames() const { return m_recordedFrames; }
        uint32_t GetLutBuilds() const { return m_lutBuilds; }

        // AP-1: used by the next Record. A disabled camera skips the volume.
        void SetAerialCamera(const AerialPerspectiveCamera& camera) { m_aerialCamera = camera; }
        // Texture3D SRV of the aerial perspective volume; valid (and readable) after a Record that built it
        // (IsAerialVolumeReady). The camera it was built for comes back from AerialVolumeCamera.
        GpuDescriptorHandle GetAerialVolumeSrv() const { return m_aerialSrv; }
        bool IsAerialVolumeReady() const { return m_aerialBuilt; }
        const AerialPerspectiveCamera& AerialVolumeCamera() const { return m_aerialCamera; }
        uint32_t GetIblFacesPerFrame() const { return m_lastIblFacesPerFrame; }
        // Next Record convolves all six IBL faces (call when the atmosphere is switched back on).
        void RequestFullIbl() { m_iblFullPending = true; }
        // Mean luminance of the upper sky hemisphere (same units as the cube), kMeanReadLag records old.
        // False until that many records have been made.
        bool GetSkyMeanLuminance(float& out) const;

    private:
        enum class Kernel
        {
            Transmittance = 0,
            MultiScattering,
            SkyView,
            SkyCube,
            Downsample,
            Irradiance,
            Prefilter,
            SkyMean,
            AerialPerspective,
            Count
        };

        bool CreateRootSignature(IRHIDevice& device);
        bool CreatePipeline(IRHIDevice& device, const std::string& computeProfile, Kernel kernel);
        bool CreateResources(IRHIDevice& device);
        bool CreateDescriptors();

        IRHIDevice* m_device = nullptr;
        SrvAllocFn m_srvAlloc;
        DescriptorHeap* m_srvHeap = nullptr;
        bool m_ready = false;

        RootSignature m_rootSignature;
        PipelineState m_pipelines[static_cast<size_t>(Kernel::Count)];
        ShaderBlobCache m_shaderBlobCache;

        Resource m_transmittanceLut;
        Resource m_multiScatteringLut;
        Resource m_skyViewLut;
        Resource m_skyCube;         // Texture2DArray x6, kSkyFaceSize, kSkyMips
        Resource m_irradianceCube;  // x6, kIrradianceFaceSize, 1 mip
        Resource m_prefilterCube;   // x6, kPrefilterFaceSize, kPrefilterMips
        Resource m_skyMeanBuffer;   // one float4 (x = mean luminance), UAV
        Resource m_aerialVolume;    // AP-1: Texture3D kAerialSize^3 RGBA16F
        Resource m_skyMeanReadback[kMeanReadbackSlots];
        const float* m_skyMeanMapped[kMeanReadbackSlots] = {};

        // SRV table (4 contiguous): transmittance, multiple scattering, sky view, sky cube (TextureCube).
        GpuDescriptorHandle m_srvTable{};
        // Downsample sources: Texture2DArray SRV of sky-cube mip m (m = 0 .. kSkyMips - 2).
        GpuDescriptorHandle m_skyMipSrv[kSkyMips - 1] = {};
        // Output UAVs (Texture2D for the LUTs, Texture2DArray x6 for the cubes).
        GpuDescriptorHandle m_transmittanceUav{};
        GpuDescriptorHandle m_multiScatteringUav{};
        GpuDescriptorHandle m_skyViewUav{};
        GpuDescriptorHandle m_skyMipUav[kSkyMips] = {};
        GpuDescriptorHandle m_irradianceUav{};
        GpuDescriptorHandle m_prefilterMipUav[kPrefilterMips] = {};
        GpuDescriptorHandle m_skyMeanUav{};
        GpuDescriptorHandle m_aerialUav{};
        GpuDescriptorHandle m_aerialSrv{};
        AerialPerspectiveCamera m_aerialCamera;
        bool m_aerialReadable = false;   // the volume is in kReadable (else UNORDERED_ACCESS)
        bool m_aerialBuilt = false;      // the last Record built it
        UINT m_descriptorIncrement = 0;
        // False until the first Record: every resource starts in UNORDERED_ACCESS.
        bool m_outputsReadable = false;

        bool m_lutsValid = false;
        float m_lutMieScale = -1.0f;
        float m_lutGroundAlbedo = -1.0f;
        uint32_t m_recordedFrames = 0;
        uint32_t m_iblNextFace = 0;
        uint32_t m_lastIblFacesPerFrame = 6;
        bool m_iblFullPending = true;
        uint32_t m_lutBuilds = 0;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }

namespace SasamiEngine::Renderer { using namespace Scene; }
