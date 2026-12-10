#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "Renderer/Lightmap/LightmapTexelBake.h"
#include "Renderer/Lightmap/LightmapUnwrap.h"
#include "Renderer/SurfaceCache/SurfaceCacheScene.h"

namespace SasamiEngine::inline Renderer::Lightmap
{
    // Lightmap L2: the renderer-side owner of a lightmap page (L1 unwrap + texel position bake) and of
    // the sun light baked into its texels. `Renderer` holds the latest one (SetLightmapScene); the
    // `lightmap scene` command builds it on a thread and hands it over.
    //
    // The sun bake is the surface cache S2 sun light moved from the mesh-card texels onto the UV2
    // texels: one SWRT shadow ray toward the sun per texel (GpuSurfaceCacheSunLighter), dilated gutter
    // texels included (they hold a neighbour's position and normal). LightmapResolveRenderPass draws
    // the page into screen space and DeferredLighting reads it (`lightmap mode vis|irr`).

    struct LightmapSunBake
    {
        bool valid = false;
        float toSun[3] = {};
        SurfaceCache::SurfaceCacheSunSettings settings;
        // One RGBA8 texel per page texel, R in the low byte (DXGI R8G8B8A8 order):
        // R = sun visibility (0 or 255), G = max(N.L, 0) x visibility at the texel normal,
        // B = 0, A = 255 for covered and dilated texels, 0 for empty ones.
        std::vector<uint32_t> texels;
        uint64_t litTexels = 0;        // facing the sun, ray reached the sky
        uint64_t shadowedTexels = 0;   // facing the sun, ray hit something
        uint64_t facingAwayTexels = 0; // N.L <= 0 (no ray, visibility 0)
        uint64_t emptyTexels = 0;
        uint32_t submits = 0;
        double gatherMs = 0.0;
        double traceMs = 0.0;
    };

    struct LightmapScene
    {
        // Meshes are held by shared pointer so the build stays valid if the scene changes.
        std::vector<std::shared_ptr<const Mesh>> meshes;
        std::vector<LightmapUnwrapInput> inputs; // point into `meshes`
        std::vector<std::string> labels;         // "model/mesh[/instance]"
        LightmapUnwrapSettings unwrapSettings;
        LightmapTexelBakeSettings bakeSettings;
        LightmapAtlasLayout layout;
        LightmapTexelBake bake;
        size_t triangles = 0;
        size_t outputVertices = 0;
        size_t sourceVertices = 0;
        double unwrapMs = 0.0;
        double bakeMs = 0.0;
        bool ok = false;
        std::string error;

        LightmapSunBake sun;
    };

    // Packs one sun texel as LightmapSunBake::texels stores it.
    inline uint32_t PackLightmapSunTexel(bool visible, float ndotl, bool covered)
    {
        const float irradiance = visible && ndotl > 0.0f ? (ndotl < 1.0f ? ndotl : 1.0f) : 0.0f;
        const uint32_t r = visible ? 255u : 0u;
        const uint32_t g = static_cast<uint32_t>(irradiance * 255.0f + 0.5f);
        const uint32_t a = covered ? 255u : 0u;
        return r | (g << 8) | (a << 24);
    }
}
