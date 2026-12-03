#pragma once

#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer::VirtualShadow
{
    class VirtualShadowClipmap;
    struct PageMarkingInput;

    struct GpuPageBuildResult
    {
        std::vector<uint32_t> flags;        // levelCount * PAGES_PER_LEVEL, 0/1
        std::vector<uint32_t> pageTable;    // physical page or UNMAPPED_PAGE, same layout
        uint32_t geometryPixels = 0;
        uint32_t outOfRangePixels = 0;
        uint32_t requested = 0;
        uint32_t mapped = 0;
    };

    // GPU twin of MarkVisiblePages + VirtualShadowPageTable::Allocate
    // (Shaders/Compute/Shadow/VirtualShadowPages_CS.hlsl: CSMark one thread per pixel, CSAllocate
    // one group scanning the flags in index order). Stage VSM-V2: a one-shot build with readback for
    // the CPU comparison (`render.vsm gpu`); the frame path that feeds it the scene depth comes
    // with the caster pass (V3).
    //
    // DX12-only for now (root descriptors need GetRhiBufferGpuAddress), like GpuHzbBuilder.
    class GpuVirtualShadowPageBuilder
    {
    public:
        bool Initialize(IRhiDevice& device, std::string& outError);
        bool IsInitialized() const { return m_device != nullptr; }
        void Shutdown();

        // Uploads the depth and clipmap, records mark + allocate, submits, waits for the GPU and
        // reads flags, page table and counters back.
        bool BuildAndReadback(const PageMarkingInput& input, const VirtualShadowClipmap& clipmap,
                              GpuPageBuildResult& outResult, std::string& outError);

        ~GpuVirtualShadowPageBuilder() { Shutdown(); }

    private:
        IRhiDevice* m_device = nullptr;
        RhiPipelineLayoutHandle m_layout{};
        RhiPipelineHandle m_markPipeline{};
        RhiPipelineHandle m_allocatePipeline{};
    };
}

namespace SasamiEngine { using namespace Renderer; }
