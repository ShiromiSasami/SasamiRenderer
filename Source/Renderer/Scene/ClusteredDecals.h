#pragma once

#include <cstdint>
#include <vector>

namespace SasamiEngine::inline Renderer::Scene::LightCBLayout
{
    struct LightCBData;
}

namespace SasamiEngine::inline Renderer
{
    // One projected decal: a box at position, rotated by yaw (around world Y) then pitch (tilts the projection
    // axis toward the box's local Z), projecting along its local +Y. size is the full box extent in metres.
    // Shared by the deferred decal pass and the clustered forward decals (render.decal deferred / clustered).
    struct DecalDesc
    {
        float position[3] = { 0.0f, 0.0f, 0.0f };
        float size[3] = { 1.0f, 1.0f, 1.0f };
        float yaw = 0.0f;   // radians
        float pitch = 0.0f; // radians; 0 projects onto floors (surfaces facing +Y), pi/2 at yaw 0 onto surfaces facing +Z
        int shape = 0;      // 0 paint splat (albedo + roughness), 1 dent (darkens the existing albedo + normal; color/roughness/metallic unused)
        float color[3] = { 0.8f, 0.1f, 0.1f }; // linear albedo
        float opacity = 1.0f;
        float roughness = 0.5f;
        float metallic = 0.0f;
        float normalStrength = 1.0f; // dent only
    };

    struct DecalFrame
    {
        // Row vectors: world = local * decalToWorld, local in the unit box [-0.5, 0.5]^3.
        float decalToWorld[16];
        // local_i = dot(world, row_i.xyz) + row_i.w
        float worldToDecal[3][4];
    };

    DecalFrame ComputeDecalFrame(const DecalDesc& decal);

    // Clustered forward decals (Doom 2016 style, binned like Drobot 2017 "Improved Culling for Tiled and
    // Clustered Rendering"): each decal's box is projected with cameraPV and marked in a 2D screen-tile bitmask
    // and a 1D log-depth bin bitmask; a surface shader ANDs the two masks at its pixel and evaluates only those
    // decals (Shaders/Raster/Geometry/Decal/ClusteredDecal.hlsli). Written into the LightCB tail so no root
    // signature changes; nullptr / empty writes count 0. Bounds are conservative, never tight.
    struct ClusteredDecalStats
    {
        uint32_t decals = 0; // decals written (visible ones)
        uint32_t tiles = 0;  // sum over decals of covered screen tiles
        uint32_t bins = 0;   // sum over decals of covered depth bins
    };
    ClusteredDecalStats WriteClusteredDecals(const std::vector<DecalDesc>* decals,
                                             const float cameraPV[16],
                                             Scene::LightCBLayout::LightCBData& cb);
}
