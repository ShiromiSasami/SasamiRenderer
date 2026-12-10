#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Graphics
{
    // A renderer feature as the UI thinks about it: one entry per group of controls that becomes
    // meaningless when the backend cannot run it.
    enum class RenderFeature : uint32_t
    {
        RenderGraph,             // the whole DX12 render-graph frame; without it nothing below runs
        VirtualGeometry,         // amplification/mesh shader cluster path
        Tessellation,
        HardwareRayTracing,      // DXR
        SoftwareRayTracing,      // SWRT shadows / reflections / ReSTIR
        ScreenSpaceReflections,
        AmbientOcclusion,        // SSAO and RTAO
        GlobalIllumination,      // probe grid / DDGI
        Particles,
        PostProcess,
        GpuTimestamps,
        Count
    };
}

namespace SasamiEngine { using namespace Renderer::Graphics; }
