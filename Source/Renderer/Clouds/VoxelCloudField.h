#pragma once

#include "Renderer/Voxel/CpuSurfaceVoxelizer.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer::Clouds
{
    // Voxel clouds after Nubis^3 (Schneider, SIGGRAPH 2023 Advances, "Nubis Cubed"; read from a secondary
    // summary only, the primary slides were not read). Each voxel carries a density and a cloud type;
    // the dimensional profile (0 at the cloud edge, 1 in the core) comes from the voxel SDF
    // (voxel.sdf, VoxelDistanceTransform). The low-resolution voxel shape is "up-rezzed" by a tiling
    // 4-channel noise eroding it more at the edge than in the core:
    //   wispy    = lerp(n.r, n.g, profile)
    //   billowy  = lerp(0.3 n.b, 0.3 n.a, profile^0.25)
    //   noise    = lerp(wispy, billowy, type)
    //   density  = saturate(remap(profile, noise, 1, 0, 1)) * voxel density * densityScale
    // CPU reference; VoxelCloudRenderPass draws the GPU twin in the frame (cloud.voxel gpu on).

    // Tiling RGBA noise volume, size^3 texels, x fastest, channels interleaved.
    //   r, g : wispy Perlin fbm (base period 4 / 8)
    //   b, a : billowy inverted-Worley fbm (Schneider 2015 weights .625/.25/.125; base cells 4 / 8)
    // Each channel is contrast-stretched to its 2..98th percentile (our step, as in CloudNoiseBaker).
    struct VoxelCloudNoise
    {
        uint32_t size = 0;
        std::vector<float> texels;
        double bakeMs = 0.0;
    };

    VoxelCloudNoise BakeVoxelCloudNoise(uint32_t size, uint32_t seed);

    // (u, v, w) in tiles; trilinear with wrap addressing. out = RGBA.
    void SampleVoxelCloudNoise(const VoxelCloudNoise& noise, float u, float v, float w, float out[4]);

    // The profile outset is capped so the dilated density still covers it.
    constexpr float MAX_PROFILE_OUTSET = 6.0f;
    constexpr uint32_t DENSITY_DILATION = 8;

    struct VoxelCloudFields
    {
        Voxel::VoxelGridDesc desc;
        Voxel::SignedDistanceGrid sdf;   // voxel units, negative inside the occupied voxels
        std::vector<float> density;      // per voxel, 0..1; occupied voxels' value grown DENSITY_DILATION voxels outward
        std::vector<float> type;         // per voxel, 0 = wispy .. 1 = billowy
        uint64_t occupied = 0;
        uint32_t occupiedMin[3] = { 0, 0, 0 };   // inclusive voxel bounds of the occupied set
        uint32_t occupiedMax[3] = { 0, 0, 0 };

        bool Empty() const { return sdf.VoxelCount() == 0; }
    };

    // density = 1 on occupied voxels, 0 elsewhere; type runs linearly from typeBottom at the lowest
    // occupied row to typeTop at the highest one (a look choice: Nubis^3 paints type by hand).
    void BuildVoxelCloudFields(const Voxel::OccupancyBitGrid& occupancy, const Voxel::VoxelGridDesc& desc,
                               float typeBottom, float typeTop, VoxelCloudFields& out);

    // World placement of the occupied voxel bounds grown by `margin` voxels on every side (clamped to
    // the grid). The whole grid when nothing is occupied.
    Voxel::VoxelGridDesc OccupiedBoundsDesc(const VoxelCloudFields& fields, uint32_t margin);

    // A cumulus-like union of spheres with a flat base, for tests and as a stand-in when no scene
    // is voxelized. The grid is res x res/2 x res voxels; `baseCentre` is the world point at the
    // middle of the flat base.
    struct SyntheticCumulusSettings
    {
        uint32_t res = 96;
        uint32_t puffs = 24;
        uint32_t seed = 1;
        float voxelSize = 1.0f;
        float baseCentre[3] = { 0.0f, 30.0f, 0.0f };
    };

    // Returns false when res < 16.
    bool BuildSyntheticCumulus(const SyntheticCumulusSettings& settings, Voxel::OccupancyBitGrid& outOccupancy,
                               Voxel::VoxelGridDesc& outDesc, uint32_t& outBaseRow);

    struct VoxelCloudShapeSettings
    {
        float outset = 2.0f;        // voxels: the profile reaches 0 this far outside the voxel faces
        float profileDepth = 6.0f;  // voxels from profile 0 to profile 1
        float noiseTile = 16.0f;    // voxels per noise tile
        float typeOverride = -1.0f; // >= 0 replaces the per-voxel type
        float densityScale = 1.0f;
    };

    // shape.outset capped at MAX_PROFILE_OUTSET. The profile is exactly 0 wherever sdf >= this.
    inline float ProfileOutset(const VoxelCloudShapeSettings& shape)
    {
        return shape.outset < MAX_PROFILE_OUTSET ? shape.outset : MAX_PROFILE_OUTSET;
    }

    float DimensionalProfile(float sdf, const VoxelCloudShapeSettings& shape);

    // The up-rez above. Exactly 0 when profile <= 0, for any noise value.
    float UprezDensity(float profile, float type, const float noise[4]);

    // Density at a point in voxel space (voxel (x,y,z) has its centre at x+0.5 ...). 0 outside the
    // grid box. outSdf (optional) receives the trilinear SDF there (+NoFeatureDistance outside).
    float SampleVoxelCloudDensity(const VoxelCloudFields& fields, const VoxelCloudNoise& noise,
                                  const VoxelCloudShapeSettings& shape, float vx, float vy, float vz,
                                  float* outSdf = nullptr);

    // Trilinear between voxel centres, coordinates clamped to the grid (same rule as SampleSdfTrilinear).
    float SampleVoxelScalarTrilinear(const std::vector<float>& values, uint32_t dimX, uint32_t dimY, uint32_t dimZ,
                                     float vx, float vy, float vz);
}

namespace SasamiEngine { using namespace Renderer; }
