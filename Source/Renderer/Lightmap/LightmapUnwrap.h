#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "Renderer/Structures/Mesh.h"

namespace SasamiEngine::Renderer::Lightmap
{
    // Lightmap UV (UV2) generation with xatlas (Libraries/xatlas, jpcy/xatlas f700c77, MIT).
    //
    // Every mesh is unwrapped by xatlas; UV sets the asset carries (Bistro's LightMapUV) are not
    // used (user decision 2026-11-10). xatlas splits vertices along chart seams, so a mesh with a
    // lightmap gets its own vertex order: `sourceVertex[i]` is the input vertex that output vertex
    // i copies, and `uv2` / `indices` follow that order. The UV2 lives in its own stream next to
    // the 48 B Vertex, which therefore keeps its layout (no change to StaticMeshCache, .sdag or
    // the quantization case).
    //
    // All meshes of one call share one atlas page, laid out at a common texel density in world
    // units, so the caller passes each mesh's object-to-world transform.

    struct LightmapUnwrapSettings
    {
        // Texels per world unit. 0 = let xatlas estimate it so the page comes out near `resolution`.
        float texelsPerUnit = 0.0f;
        // Target page size when texelsPerUnit is 0 (0 = xatlas default, about 1024).
        uint32_t resolution = 512;
        // Empty texels between charts. Bilinear sampling and the bake's dilation need >= 1.
        uint32_t padding = 2;
        // Charts larger than this many texels are scaled down (0 = no limit).
        uint32_t maxChartSize = 0;
        // xatlas chart growth iterations (higher = better charts, slower).
        uint32_t chartIterations = 1;
        // Brute-force packing (slower, tighter). Off = xatlas's random placement.
        bool bruteForcePack = false;
    };

    struct LightmapUnwrapInput
    {
        const Mesh* mesh = nullptr;
        // Row-major, row-vector object-to-world transform (p' = p * M, translation in [12..14]).
        float objectToWorld[16] = {
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1,
        };
    };

    // The separate UV2 stream of one mesh.
    struct LightmapMeshLayout
    {
        std::vector<uint32_t> sourceVertex; // output vertex -> input vertex (xatlas xref)
        std::vector<float> uv2;             // 2 floats per output vertex, normalized to the page [0,1]
        std::vector<uint32_t> indices;      // triangle list into the output vertices
        uint32_t chartCount = 0;
    };

    struct LightmapAtlasLayout
    {
        uint32_t width = 0;   // page size in texels
        uint32_t height = 0;
        float texelsPerUnit = 0.0f;
        float utilization = 0.0f; // share of the page covered by charts (xatlas)
        uint32_t chartCount = 0;
        std::vector<LightmapMeshLayout> meshes; // one per input, same order
    };

    // Unwraps and packs every input into one page. False (with `outError`) when an input is not an
    // indexed triangle list, xatlas rejects a mesh, or the result needs more than one page.
    bool UnwrapLightmapAtlas(const std::vector<LightmapUnwrapInput>& inputs,
                             const LightmapUnwrapSettings& settings,
                             LightmapAtlasLayout& outLayout,
                             std::string* outError = nullptr);

    // Rebuilds `source` in the layout's vertex order: vertices copied through sourceVertex,
    // indices from the layout. The result lines up with layout.uv2 vertex for vertex.
    Mesh BuildLightmapVertexOrder(const Mesh& source, const LightmapMeshLayout& layout);
}

namespace SasamiEngine { using namespace Renderer; }
