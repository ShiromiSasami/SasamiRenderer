#pragma once

#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer::SurfaceCache
{
    // Mirrors SurfaceCacheTexelSample in Shaders/RayTracing/SurfaceCache/SurfaceCacheSunShadow_CS.hlsl.
    struct SurfaceCacheTexelSampleGpu
    {
        float position[3];
        float pad0;
        float normal[3];
        float pad1;
    };
    static_assert(sizeof(SurfaceCacheTexelSampleGpu) == 32, "must match the HLSL SurfaceCacheTexelSample");

    // The six SWRT buffers (GpuSoftwareRayTracer::BvhGpuAddresses) the shadow rays trace against.
    struct SurfaceCacheBvhAddresses
    {
        RhiGpuAddress bvhNodes = 0;
        RhiGpuAddress triangles = 0;
        RhiGpuAddress meshInfo = 0;
        RhiGpuAddress instances = 0;
        RhiGpuAddress tlasNodes = 0;
        RhiGpuAddress materials = 0;
    };

    // Surface cache S2: traces one any-hit ray per texel sample toward the sun on the SWRT BVH
    // (SurfaceCacheSunShadow_CS, TraceAnyHit of SWRT_Traversal.hlsli: opaque triangles, no alpha
    // mask). One-shot like GpuHzbBuilder: each chunk uploads, dispatches, submits and waits for the
    // GPU. DX12 only (root descriptors from GetRhiBufferGpuAddress, BVH addresses are D3D12 VAs).
    class GpuSurfaceCacheSunLighter
    {
    public:
        bool Initialize(IRhiDevice& device, std::string& outError);
        bool IsInitialized() const { return m_device != nullptr; }
        void Shutdown();

        // outVisible[i] = 1 when the sun is visible from samples[i], else 0. The BVH must stay
        // alive until this returns (it waits for the GPU after every chunk).
        bool Trace(const SurfaceCacheBvhAddresses& bvh,
                   const std::vector<SurfaceCacheTexelSampleGpu>& samples,
                   const float toSun[3], float normalBias, float maxDistance, uint32_t samplesPerSubmit,
                   std::vector<uint32_t>& outVisible, uint32_t& outSubmits, std::string& outError);

        ~GpuSurfaceCacheSunLighter() { Shutdown(); }

    private:
        IRhiDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_layout{};
        RhiPipelineHandle m_pipeline{};
    };
}

namespace SasamiEngine { using namespace Renderer; }
