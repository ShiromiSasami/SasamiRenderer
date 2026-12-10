#pragma once

#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    class GpuVirtualShadowPageBuilder;
    class GpuVirtualShadowRasterizer;

    // Both checks take initialized device-lifetime instances (VirtualShadowFrameRenderer owns them):
    // IRhiDevice has no pipeline destruction, so building them per command would leak PSOs.
    // `render.vsm gpu [w h]`: marks and allocates the pages of the synthetic ground view on the GPU
    // (GpuVirtualShadowPageBuilder) and compares with the CPU reference, with the default pool and a
    // 64-page pool that overflows. Blocks until the GPU is idle. DX12 only.
    std::string RunGpuVirtualShadowCheck(GpuVirtualShadowPageBuilder& builder, uint32_t width, uint32_t height);

    // `render.vsm raster [w h]`: draws the synthetic ground and a few boxes into the physical pool
    // of the synthetic view's CPU page table (GpuVirtualShadowRasterizer) and compares every pool
    // texel with a CPU rasteriser (texel centres, barycentric depth, max). Texels within the
    // rasteriser's snapping / clipping error of a triangle edge are skipped, depths compared with
    // a tolerance from the triangle's depth slope. Blocks until the GPU is idle. DX12 only.
    std::string RunGpuVirtualShadowRasterCheck(GpuVirtualShadowRasterizer& rasterizer, uint32_t width, uint32_t height);
}
