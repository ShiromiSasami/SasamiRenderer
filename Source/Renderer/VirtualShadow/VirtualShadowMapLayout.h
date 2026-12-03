#pragma once

#include <cstdint>

namespace SasamiEngine::Renderer::VirtualShadow
{
    // Virtual shadow map (UE5 "Virtual Shadow Maps", Lauritzen, SIGGRAPH 2021 "Shadows in UE5"):
    // a directional light keeps one 16384^2 virtual depth map per clipmap level, split into 128^2
    // pages; only pages that visible pixels need get a physical page in a shared pool.
    // Not to be confused with DirectionalShadowMode::Vsm, which is a Variance Shadow Map.
    constexpr uint32_t PAGE_SIZE = 128;                                // texels per page edge
    constexpr uint32_t PAGES_PER_AXIS = 128;                           // pages per level edge
    constexpr uint32_t VIRTUAL_SIZE = PAGE_SIZE * PAGES_PER_AXIS;      // 16384 texels per level edge
    constexpr uint32_t PAGES_PER_LEVEL = PAGES_PER_AXIS * PAGES_PER_AXIS;
    constexpr uint32_t UNMAPPED_PAGE = 0xFFFFFFFFu;

    struct VirtualShadowSettings
    {
        // Level l covers a light-space square of half extent 2^l metres around the camera
        // (snapped to its page grid). UE uses levels 6..22 in centimetres; these are metres.
        // At 720 px and 60 deg the camera-distance range is ~0.04 m (level -1) .. ~2.5 km (15).
        int firstLevel = -1;
        int lastLevel = 15;
        // Added to the level picked so one shadow texel matches one screen pixel (UE
        // r.Shadow.Virtual.ResolutionLodBiasDirectional). Positive = coarser, fewer pages.
        float lodBias = 0.0f;
        // Light-space depth kept on either side of the camera (metres).
        float depthRange = 1000.0f;
        // Physical pool: poolPagesPerAxis^2 pages of PAGE_SIZE^2 texels (64 -> 8192^2, 4096 pages).
        uint32_t poolPagesPerAxis = 64;
        // Shadow texels the lookup filter reads around its centre; pages that far away are marked too.
        uint32_t filterTexels = 2;

        int LevelCount() const { return lastLevel - firstLevel + 1; }
        uint32_t PoolPageCount() const { return poolPagesPerAxis * poolPagesPerAxis; }
    };
}

namespace SasamiEngine { using namespace Renderer; }
