#pragma once

#include "Renderer/RHI/RhiDevice.h"
#include "Renderer/Voxel/SdfSphereTracer.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Voxel
{
    // Per-pixel result of the GPU tracer, mirrors TraceResult in SdfSphereTrace_CS.hlsl.
    struct GpuSdfTracePixel
    {
        float t = -1.0f;        // world units along the normalized ray, -1 on a miss
        uint32_t steps = 0;
        uint32_t bgra = 0;      // B in the low byte (PngWriter order)
        uint32_t pad = 0;
    };
    static_assert(sizeof(GpuSdfTracePixel) == 16, "GpuSdfTracePixel must match the HLSL TraceResult layout");

    // GPU twin of RenderSdfTraceImage (5e-3b): Shaders/Compute/Voxel/SdfSphereTrace_CS.hlsl traces the
    // R32F SDF texture (CreateRhiTexture3DFromData, as `voxel.sdf upload`), one thread per pixel, with the same camera rays,
    // trilinear sample (Load + manual lerp), step rule and shading, and the result is read back.
    // `voxel.sdf.trace check` compares it with the CPU tracer.
    //
    // One-shot validation path (submit + wait), nothing is drawn in the frame. DXIL only, so Initialize
    // fails on every backend but D3D12.
    class GpuSdfSphereTracer
    {
    public:
        bool Initialize(IRhiDevice& device, std::string& outError);
        bool IsInitialized() const { return m_device != nullptr; }

        // `texture` must be an R32F 3D texture of desc's dims in the shader-resource state.
        bool Trace(RhiTextureHandle texture, const VoxelGridDesc& desc, const SdfTraceCamera& camera,
                   uint32_t width, uint32_t height, const SdfTraceSettings& settings,
                   std::vector<GpuSdfTracePixel>& outPixels, std::string& outError);

    private:
        IRhiDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_bindableLayout{};
        RhiPipelineHandle m_bindablePipeline{};
        // t0 texture, t1 params, u0 output -- one descriptor per root table slot.
        RhiDescriptorAllocation m_descriptors{};
    };
}
