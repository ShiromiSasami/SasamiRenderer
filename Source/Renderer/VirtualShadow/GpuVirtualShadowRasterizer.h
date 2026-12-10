#pragma once

#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    class VirtualShadowClipmap;

    // Caster pass of the virtual shadow map (Shaders/Raster/Shadow/VirtualShadowRaster.hlsl): every
    // clipmap level is drawn over its 16384^2 virtual viewport, the pixel shader keeps texels of
    // mapped pages only and writes the nearest reverse-Z depth into the physical pool with an atomic
    // max. Stage VSM-V3: a one-shot draw of a world-space triangle list with readback for the CPU
    // comparison (`render.vsm raster`); drawing the scene's meshes in the frame comes next.
    //
    // DX12-only for now (root descriptors need GetRhiBufferGpuAddress and the pixel-shader UAV).
    class GpuVirtualShadowRasterizer
    {
    public:
        bool Initialize(IRhiDevice& device, std::string& outError);
        bool IsInitialized() const { return m_device != nullptr; }
        void Shutdown();

        // triangles: world xyz per vertex, three vertices per triangle. pageTable: levelCount *
        // PAGES_PER_LEVEL physical pages (UNMAPPED_PAGE for none). outPool: the pool after the draw,
        // (poolPagesPerAxis * PAGE_SIZE)^2 depth bits, row-major, 0 = nothing drawn.
        bool RasterizeAndReadback(const VirtualShadowClipmap& clipmap, const std::vector<float>& triangles,
                                  const std::vector<uint32_t>& pageTable, std::vector<uint32_t>& outPool,
                                  std::string& outError);

        ~GpuVirtualShadowRasterizer() { Shutdown(); }

    private:
        IRhiDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_layout{};
        RhiPipelineHandle m_pipeline{};
    };
}
