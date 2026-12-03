#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Renderer/Lightmap/LightmapUnwrap.h"

namespace SasamiEngine::Renderer::Lightmap
{
    // CPU "position bake" of a lightmap page: for every texel centre covered by a UV2 triangle it
    // stores the world position and world normal of that surface point. This is the G-buffer the
    // later lighting bake traces from (UE Lightmass / Unity's progressive lightmapper both start
    // from such a texel position map); nothing is lit here yet.
    //
    // Coverage is decided at texel centres (x + 0.5, y + 0.5 in texel units) with a top-left style
    // tie rule, so a centre on an edge shared by two triangles of one chart belongs to exactly one
    // of them. A centre claimed by two triangles is counted in overlapTexels (charts must not
    // overlap). After coverage, `dilateTexels` passes copy covered texels into empty 8-neighbours,
    // which fills the gutter that bilinear sampling reads; dilated texels are marked separately.

    struct LightmapTexelBakeSettings
    {
        uint32_t dilateTexels = 2;
    };

    enum class LightmapTexelState : uint8_t
    {
        Empty = 0,
        Covered = 1,
        Dilated = 2,
    };

    struct LightmapTexelBake
    {
        static constexpr uint32_t INVALID = 0xFFFFFFFFu;

        uint32_t width = 0;
        uint32_t height = 0;
        std::vector<float> position;    // 3 floats per texel, world space
        std::vector<float> normal;      // 3 floats per texel, world space, unit length
        std::vector<uint32_t> mesh;     // input mesh index, INVALID when empty
        std::vector<uint32_t> triangle; // triangle index in that mesh's layout, INVALID when empty
        std::vector<LightmapTexelState> state;

        uint32_t coveredTexels = 0;
        uint32_t dilatedTexels = 0;
        uint32_t overlapTexels = 0;     // centres a second triangle also covered (kept by the first)
        uint32_t degenerateTriangles = 0; // UV area ~0 (xatlas leaves uncharted faces at (0,0))

        size_t TexelIndex(uint32_t x, uint32_t y) const { return static_cast<size_t>(y) * width + x; }
    };

    // `inputs` and `layout` must come from the same UnwrapLightmapAtlas call (same order).
    bool BakeLightmapTexels(const std::vector<LightmapUnwrapInput>& inputs,
                            const LightmapAtlasLayout& layout,
                            const LightmapTexelBakeSettings& settings,
                            LightmapTexelBake& outBake,
                            std::string* outError = nullptr);
}

namespace SasamiEngine { using namespace Renderer; }
