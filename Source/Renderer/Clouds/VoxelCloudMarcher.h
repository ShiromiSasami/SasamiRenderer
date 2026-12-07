#pragma once

#include "Renderer/Clouds/VoxelCloudField.h"
#include "Renderer/Voxel/SdfSphereTracer.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer::Clouds
{
    // CPU ray marcher for VoxelCloudFields, the reference of the GPU twin
    // (Shaders/Effects/Volumetric/Cloud/VoxelCloud_March.hlsli; VoxelCloudRenderPass, GpuVoxelCloudMarcher).
    //
    // Samples sit on a fixed lattice per ray, t_k = tNear + (jitter + k) * step (jitter = interleaved
    // gradient noise per pixel). Space skipping: where the SDF says the profile is 0 (sdf >= outset),
    // the march jumps over every lattice point within (sdf - outset) * skipScale. The trilinear SDF
    // changes by at most sqrt(3) per voxel (each axis derivative is a mean of neighbour differences,
    // each <= 1), so skipScale <= 1/sqrt(3) only skips points whose density is exactly 0, and the
    // image equals the one without skipping bit for bit (the selftest checks it).
    //
    // Lighting per sample: Frostbite step integration (Hillaire 2015), sun light through a short
    // march toward the sun (Beer-Lambert), the Beer-powder term of Schneider 2015 blended in away
    // from the sun (the blend weight is ours, first octave only), a two-lobe Henyey-Greenstein phase,
    // Wrenninge 2013 multiple-scattering octaves and a constant ambient that runs from ambientBottom
    // to ambientTop with height in the grid. Values are look values.
    struct VoxelCloudRenderSettings
    {
        VoxelCloudShapeSettings shape;
        float step = 0.5f;            // voxels between lattice samples
        bool skip = true;
        float skipScale = 0.55f;      // <= 1/sqrt(3)
        float extinction = 0.35f;     // per voxel at density 1
        float albedo = 0.97f;         // scattering share of the extinction
        float sunDirection[3] = { 0.55f, 0.6f, -0.35f };   // toward the sun, need not be normalized
        float sunColor[3] = { 1.0f, 0.95f, 0.88f };
        float sunIntensity = 18.0f;
        float ambientTop[3] = { 0.55f, 0.65f, 0.85f };
        float ambientBottom[3] = { 0.28f, 0.30f, 0.36f };
        float ambientIntensity = 1.0f;
        float phaseForwardG = 0.6f;
        float phaseBackG = -0.25f;
        float phaseForwardWeight = 0.7f;
        float powder = 0.5f;          // 0 = Beer only
        // Multiple-scattering octaves (Wrenninge 2013): octave i adds b^i sun * phase(g c^i) e^(-a^i tau).
        uint32_t scatterOctaves = 3;  // 1 = single scattering only
        float octaveExtinction = 0.5f;    // a
        float octaveContribution = 0.5f;  // b
        float octaveEccentricity = 0.5f;  // c
        uint32_t lightSteps = 6;
        float lightStep0 = 0.75f;     // voxels; each light step doubles
        float exposure = 1.0f;
    };

    struct VoxelCloudImageStats
    {
        uint64_t raysInBox = 0;
        uint64_t latticePoints = 0;    // lattice points evaluated (SDF read)
        uint64_t skippedPoints = 0;    // lattice points jumped over
        uint64_t densitySamples = 0;   // lattice points with density > 0
        uint64_t lightSamples = 0;
        uint64_t coveredPixels = 0;    // transmittance < 0.99
    };

    // BGRA8, top row first (PngWriter order). outTransmittance (optional) receives the view
    // transmittance per pixel. Background is a fixed sky gradient.
    void RenderVoxelCloudImage(const VoxelCloudFields& fields, const VoxelCloudNoise& noise,
                               const VoxelCloudRenderSettings& settings, const Voxel::SdfTraceCamera& camera,
                               uint32_t width, uint32_t height, std::vector<uint8_t>& outBgra,
                               VoxelCloudImageStats& outStats, std::vector<float>* outTransmittance = nullptr);

    // The second half of RenderVoxelCloudImage: puts the fixed sky behind each pixel's march result
    // (radiance rgb, transmittance; top row first), applies the exposure and writes BGRA8. The GPU
    // comparison (GpuVoxelCloudMarcher) goes through it too, so both images share this step.
    void ComposeVoxelCloudImage(const VoxelCloudRenderSettings& settings, const Voxel::SdfTraceCamera& camera,
                                uint32_t width, uint32_t height, const std::vector<float>& radianceTransmittance,
                                std::vector<uint8_t>& outBgra);

    // A camera looking at the grid centre from the -z side, slightly above, at a distance that
    // frames the whole grid (60 deg vertical fov).
    Voxel::SdfTraceCamera FrameVoxelCloudCamera(const Voxel::VoxelGridDesc& desc, float aspectRatio);
}

namespace SasamiEngine { using namespace Renderer; }
