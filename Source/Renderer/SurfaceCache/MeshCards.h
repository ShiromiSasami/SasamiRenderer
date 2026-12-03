#pragma once

#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "Renderer/Structures/Mesh.h"

namespace SasamiEngine::Renderer::SurfaceCache
{
    // Surface cache stage S1 (CPU only, nothing is lit or drawn): Lumen-style mesh cards.
    //
    // Design reference: Wright, Narkowicz, Kelly, "Lumen: Real-time Global Illumination in Unreal
    // Engine 5" (SIGGRAPH 2022 Advances). Lumen parameterizes a mesh's surface with a few "cards",
    // orthographic captures from the faces of boxes around the mesh, packs the captures into one
    // atlas and caches lighting per card texel. No UV2 is needed (user decision 2026-11-10).
    //
    // What this file does (and how it differs from Lumen; the talk was not re-read for this stage):
    // - Cards are the 6 faces of the mesh-LOCAL bounding box (Lumen 5.0+ fits several oriented
    //   boxes per mesh by clustering surfels; one box per mesh is the simplest version of that).
    //   Being local, the card set of a mesh is the same for every instance; resolution follows the
    //   instance's world size: ceil(world extent * texelsPerUnit), clamped to [min, max] per side
    //   (Lumen picks the capture resolution per frame from screen size).
    // - Each card is captured by rasterizing the mesh along the card axis into its texel grid,
    //   keeping the nearest surface (depth from the card face, local units) and its triangle.
    //   Cards whose box face is flat (zero extent) or that capture no texel are dropped.
    // - Captures are packed into one page with a shelf packer (Lumen: fixed 4096^2 atlas with
    //   128^2 physical pages and streaming; not done).
    // - `coverage` is the share of the mesh's world surface area that some card sees, measured by
    //   sampling every triangle: a sample counts when the card texel it projects to holds a depth
    //   within `depthToleranceTexels` texels of the sample. Surfaces hidden from all six box
    //   directions (inner walls, undersides of overhangs) are not covered; that is the known limit
    //   of card parameterizations and why Lumen uses several boxes per mesh.

    struct MeshCardSettings
    {
        float texelsPerUnit = 4.0f;    // texels per world unit along each card side
        uint32_t minResolution = 4;    // per side, after the texelsPerUnit estimate
        uint32_t maxResolution = 64;
        uint32_t padding = 1;          // empty texels between cards in the atlas and at its border
        uint32_t maxPageSize = 16384;  // packing fails when the page would be wider than this
        float depthToleranceTexels = 1.5f;
        uint32_t coverageSubdivision = 3; // n -> n(n+1)/2 samples per triangle
    };

    struct MeshCardInput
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

    struct MeshCard
    {
        static constexpr uint32_t INVALID = 0xFFFFFFFFu;

        uint32_t input = 0;   // index into the inputs
        uint32_t face = 0;    // 0..5 = +X, -X, +Y, -Y, +Z, -Z (outward box face normal, mesh-local)
        float localMin[3] = {};
        float localMax[3] = {};
        uint32_t width = 0;   // texels along local axis (axis + 1) % 3
        uint32_t height = 0;  // texels along local axis (axis + 2) % 3
        uint32_t atlasX = 0;
        uint32_t atlasY = 0;

        // depth from the card face into the box, local units (+inf = nothing captured);
        // triangle = index of the triangle (indices / 3) that was nearest.
        std::vector<float> depth;
        std::vector<uint32_t> triangle;
        uint32_t coveredTexels = 0;

        uint32_t Axis() const { return face / 2; }
        bool Positive() const { return (face & 1u) == 0; }
        uint32_t UAxis() const { return (Axis() + 1) % 3; }
        uint32_t VAxis() const { return (Axis() + 2) % 3; }
        size_t TexelIndex(uint32_t x, uint32_t y) const { return static_cast<size_t>(y) * width + x; }
        // Mesh-local position of a captured texel centre (undefined for empty texels).
        void TexelLocalPosition(uint32_t x, uint32_t y, float out[3]) const;
    };

    struct MeshCardBuild
    {
        std::vector<MeshCard> cards;  // kept cards, input order then face order
        uint32_t pageWidth = 0;
        uint32_t pageHeight = 0;
        uint32_t droppedFlatCards = 0;  // box face with zero extent on one side
        uint32_t droppedEmptyCards = 0; // captured nothing
        uint64_t cardTexels = 0;        // sum of width * height of kept cards
        uint64_t coveredTexels = 0;
        uint32_t degenerateTriangles = 0; // zero world area, left out of the coverage
        double surfaceArea = 0.0;       // world area of all input triangles
        double coveredArea = 0.0;       // world area some card sees (sampled)
        std::vector<double> inputCoverage; // coveredArea / area per input (1 when the area is 0)

        double Coverage() const { return surfaceArea > 0.0 ? coveredArea / surfaceArea : 1.0; }
        // Bytes of the S1 capture data (depth + triangle per card texel).
        uint64_t CaptureBytes() const { return cardTexels * (sizeof(float) + sizeof(uint32_t)); }
    };

    // Builds, captures and packs the cards of every input and measures the coverage. False (with
    // `outError`) when an input is not an indexed triangle list or the page exceeds maxPageSize.
    bool BuildMeshCards(const std::vector<MeshCardInput>& inputs,
                        const MeshCardSettings& settings,
                        MeshCardBuild& outBuild,
                        std::string* outError = nullptr);

    // Page texels claimed by more than one card rectangle grown by `padding` on the right and
    // bottom (0 = the padding rule holds). Returns UINT64_MAX when the page is too large to test
    // and UINT64_MAX - 1 when a rectangle leaves the page or its border padding.
    uint64_t CountAtlasOverlapTexels(const MeshCardBuild& build, uint32_t padding);
}

namespace SasamiEngine { using namespace Renderer; }
