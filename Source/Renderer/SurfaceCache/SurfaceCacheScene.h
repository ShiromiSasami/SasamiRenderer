#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Renderer/SurfaceCache/MeshCards.h"

namespace SasamiEngine::Renderer::SurfaceCache
{
    // Surface cache stage S2: the renderer-side owner of a card build (S1) and of the sun light
    // baked into its texels. `Renderer` holds the latest one (SetSurfaceCacheScene); the
    // `surfacecache` debug command builds it on a thread and hands it over.
    //
    // Sun light per texel = max(N.L, 0) x visibility, one SWRT shadow ray toward the sun per texel
    // (GpuSurfaceCacheSunLighter). Plain irradiance factor: no light colour or intensity, no
    // albedo, no bounce; nothing reads it in DeferredLighting yet.

    struct SurfaceCacheSunSettings
    {
        float normalBias = 0.02f;  // world units the ray origin moves along the texel normal
        float maxDistance = 0.0f;  // 0 = twice the diagonal of the texel bounds
        uint32_t samplesPerSubmit = 1u << 20; // one submit + GPU wait per chunk (keeps each well under TDR)
    };

    struct SurfaceCacheSunLight
    {
        static constexpr float EMPTY = -1.0f;

        bool valid = false;
        float toSun[3] = {};
        SurfaceCacheSunSettings settings;
        // values[cardOffset[c] + card.TexelIndex(x, y)] for card c: max(N.L, 0) x visibility in
        // [0, 1], EMPTY for texels that captured nothing.
        std::vector<uint64_t> cardOffset;
        std::vector<float> values;
        uint64_t litTexels = 0;        // facing the sun, ray reached the sky
        uint64_t shadowedTexels = 0;   // facing the sun, ray hit something
        uint64_t facingAwayTexels = 0; // N.L <= 0 (no ray)
        uint64_t emptyTexels = 0;
        uint32_t submits = 0;
        double gatherMs = 0.0; // CPU: texel positions and normals
        double traceMs = 0.0;  // upload + dispatch + wait + readback, all chunks
    };

    struct SurfaceCacheScene
    {
        // Meshes are held by shared pointer so the build stays valid if the scene changes.
        std::vector<std::shared_ptr<const Mesh>> meshes;
        std::vector<MeshCardInput> inputs; // point into `meshes`
        MeshCardSettings settings;
        MeshCardBuild build;
        size_t triangles = 0;
        uint64_t overlap = 0;
        double buildMs = 0.0;
        bool ok = false;
        std::string error;

        SurfaceCacheSunLight sun;
    };

    // World normal of a mesh-local direction (cofactor of the upper 3x3 times sign(det), so
    // non-uniform scale and mirroring are both handled). Unit length, or zero for a zero input.
    void TransformNormalToWorld(const float objectToWorld[16], const float localNormal[3], float out[3]);

    // World geometric normal of an input triangle (winding order, not oriented).
    void WorldTriangleNormal(const MeshCardInput& input, uint32_t triangle, float out[3]);

    // World position and normal of a captured card texel. The normal is the captured triangle's,
    // flipped to face the card (the side the card saw). False for an empty texel.
    bool CardTexelWorldSample(const MeshCardInput& input, const MeshCard& card, uint32_t x, uint32_t y,
                              float outPosition[3], float outNormal[3]);

    // CPU reference for the S2 shadow rays: true when no triangle of `inputs` (both faces,
    // Moeller-Trumbore in world space, brute force) lies on origin + t * dir for t in (1e-4, maxDistance).
    // Only the build's own inputs are tested, unlike the SWRT BVH, which holds the whole scene.
    bool CpuRayReachesSky(const std::vector<MeshCardInput>& inputs, const float origin[3], const float dir[3],
                          float maxDistance);
}

namespace SasamiEngine { using namespace Renderer; }
