#pragma once

#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    class VirtualShadowClipmap;
    struct PageMarkingInput;

    // Counter slots of VirtualShadowPages_CS.hlsl (COUNTER_COUNT): [0] geometry pixels,
    // [1] out-of-range pixels, [2] requested, [3] mapped, [4 + level] requested pages per level.
    constexpr uint32_t VSM_MAX_LEVELS = 32;
    constexpr uint32_t VSM_COUNTER_COUNT = 4 + VSM_MAX_LEVELS;

    // Mirrors VsmPageParams in VirtualShadowPages_CS.hlsl (structured element).
    struct VsmPageParamsGpu
    {
        float invViewProjection[16];
        float cameraPosInvWidth[4];
        float rightInvHeight[4];
        float upFootprintScaleSq[4];
        float forwardHalfInvDepthRange[4];
        uint32_t width;
        uint32_t height;
        uint32_t levelCount;
        uint32_t filterTexels;
        int32_t firstLevel;
        int32_t lastLevel;
        uint32_t poolPageCount;
        uint32_t poolPagesPerAxis;
    };
    static_assert(sizeof(VsmPageParamsGpu) == 160, "VsmPageParamsGpu must match the HLSL VsmPageParams layout");

    // Shared by the one-shot build and the frame path (VirtualShadowFrameRenderer). input.depth is not read.
    VsmPageParamsGpu MakeVsmPageParams(const PageMarkingInput& input, const VirtualShadowClipmap& clipmap);
    // Per level: centre xyz, 0.5 / radius (g_levels).
    std::vector<float> MakeVsmLevelData(const VirtualShadowClipmap& clipmap);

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
