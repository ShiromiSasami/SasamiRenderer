#include "Renderer/Clouds/VoxelCloudSelfTest.h"

#include "Renderer/Clouds/VoxelCloudField.h"
#include "Renderer/Clouds/VoxelCloudMarcher.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <sstream>
#include <vector>

namespace SasamiEngine::inline Renderer::Clouds
{
    bool RunVoxelCloudSelfTest(std::string& outReport)
    {
        std::ostringstream fail;
        int checks = 0;
        auto check = [&](bool ok, const char* name) {
            ++checks;
            if (!ok && fail.tellp() == std::streampos(0)) {
                fail << name;
            }
        };

        // (a) Noise: every texel finite in [0, 1], each channel spans most of the range, wrap repeats.
        const VoxelCloudNoise noise = BakeVoxelCloudNoise(16, 7);
        bool inRange = noise.texels.size() == size_t(16) * 16 * 16 * 4;
        float low[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        float high[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        for (size_t i = 0; inRange && i < noise.texels.size(); ++i) {
            const float v = noise.texels[i];
            if (!std::isfinite(v) || v < 0.0f || v > 1.0f) {
                inRange = false;
            }
            low[i % 4] = std::min(low[i % 4], v);
            high[i % 4] = std::max(high[i % 4], v);
        }
        check(inRange, "noiseRange");
        check(high[0] - low[0] > 0.9f && high[1] - low[1] > 0.9f && high[2] - low[2] > 0.9f &&
              high[3] - low[3] > 0.9f, "noiseSpan");
        float a[4];
        float b[4];
        SampleVoxelCloudNoise(noise, 0.3125f, 0.75f, 0.1875f, a);
        SampleVoxelCloudNoise(noise, 1.3125f, -0.25f, 2.1875f, b);
        check(std::memcmp(a, b, sizeof(a)) == 0, "noiseWrap");

        // (b) Up-rez: 0 at profile 0 (also for noise 1), 1 at profile 1, monotone in the profile.
        const float noiseOne[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
        const float noiseHalf[4] = { 0.5f, 0.6f, 0.4f, 0.7f };
        check(UprezDensity(0.0f, 0.0f, noiseOne) == 0.0f && UprezDensity(0.0f, 1.0f, noiseHalf) == 0.0f,
              "uprezZero");
        check(UprezDensity(1.0f, 0.0f, noiseHalf) == 1.0f && UprezDensity(1.0f, 1.0f, noiseHalf) == 1.0f,
              "uprezOne");
        bool monotone = true;
        for (int type = 0; type <= 4; ++type) {
            float previous = 0.0f;
            for (int i = 0; i <= 64; ++i) {
                const float value = UprezDensity(static_cast<float>(i) / 64.0f, static_cast<float>(type) / 4.0f,
                                                 noiseHalf);
                if (value + 1.0e-6f < previous) {
                    monotone = false;
                }
                previous = value;
            }
        }
        check(monotone, "uprezMonotone");
        // Billowy erodes less than wispy at the same profile (n.b, n.a are scaled by 0.3).
        check(UprezDensity(0.6f, 1.0f, noiseHalf) > UprezDensity(0.6f, 0.0f, noiseHalf), "billowyDenser");

        // (c) Synthetic cumulus.
        SyntheticCumulusSettings synth;
        synth.res = 48;
        synth.puffs = 8;
        Voxel::OccupancyBitGrid occupancy;
        Voxel::VoxelGridDesc desc;
        uint32_t baseRow = 0;
        const bool built = BuildSyntheticCumulus(synth, occupancy, desc, baseRow);
        check(built && occupancy.CountOccupied() > 0, "synthBuilt");
        bool flatBase = true;
        bool baseTouched = false;
        for (uint32_t z = 0; z < occupancy.DimZ(); ++z) {
            for (uint32_t y = 0; y < occupancy.DimY(); ++y) {
                for (uint32_t x = 0; x < occupancy.DimX(); ++x) {
                    if (occupancy.Test(x, y, z)) {
                        flatBase = flatBase && y >= baseRow;
                        baseTouched = baseTouched || y == baseRow;
                    }
                }
            }
        }
        check(flatBase && baseTouched, "synthFlatBase");

        VoxelCloudFields fields;
        BuildVoxelCloudFields(occupancy, desc, 0.3f, 1.0f, fields);
        check(fields.occupied == occupancy.CountOccupied() &&
              fields.sdf.CountSignMismatches(occupancy) == 0, "fieldsSdf");

        // (d) Zero density wherever sdf >= outset (what space skipping relies on).
        VoxelCloudShapeSettings shape;
        shape.outset = 1.5f;
        shape.noiseTile = 12.0f;
        const VoxelCloudNoise fieldNoise = BakeVoxelCloudNoise(16, 3);
        uint64_t outsideSamples = 0;
        uint64_t outsideNonZero = 0;
        uint64_t insideNonZero = 0;
        uint32_t state = 12345u;
        auto nextUnit = [&state]() {
            state = state * 1664525u + 1013904223u;
            return static_cast<float>(state >> 8) * (1.0f / 16777216.0f);
        };
        for (int i = 0; i < 20000; ++i) {
            const float p[3] = { nextUnit() * static_cast<float>(desc.dimX), nextUnit() * static_cast<float>(desc.dimY),
                                 nextUnit() * static_cast<float>(desc.dimZ) };
            float sdf = 0.0f;
            const float density = SampleVoxelCloudDensity(fields, fieldNoise, shape, p[0], p[1], p[2], &sdf);
            if (sdf >= ProfileOutset(shape)) {
                ++outsideSamples;
                outsideNonZero += density != 0.0f ? 1u : 0u;
            } else if (density > 0.0f) {
                ++insideNonZero;
            }
        }
        check(outsideSamples > 0 && outsideNonZero == 0, "zeroOutside");
        check(insideNonZero > 0, "densityInside");

        // (e) Space skipping is invisible: same bytes and transmittance, fewer lattice points.
        VoxelCloudRenderSettings render;
        render.shape = shape;
        const uint32_t width = 64;
        const uint32_t height = 40;
        const Voxel::SdfTraceCamera camera = FrameVoxelCloudCamera(desc, float(width) / float(height));
        std::vector<uint8_t> skipImage;
        std::vector<uint8_t> fullImage;
        std::vector<float> skipT;
        std::vector<float> fullT;
        VoxelCloudImageStats skipStats;
        VoxelCloudImageStats fullStats;
        render.skip = true;
        RenderVoxelCloudImage(fields, fieldNoise, render, camera, width, height, skipImage, skipStats, &skipT);
        render.skip = false;
        RenderVoxelCloudImage(fields, fieldNoise, render, camera, width, height, fullImage, fullStats, &fullT);
        check(skipImage == fullImage && skipT == fullT, "skipIdentical");
        check(skipStats.skippedPoints > 0 && skipStats.latticePoints < fullStats.latticePoints &&
              skipStats.densitySamples == fullStats.densitySamples, "skipFewer");
        check(skipStats.coveredPixels > 0 && skipStats.coveredPixels < uint64_t(width) * height, "cloudInFrame");

        if (fail.tellp() != std::streampos(0)) {
            outReport = "FAIL " + fail.str() + " checks=" + std::to_string(checks);
            return false;
        }
        std::ostringstream ok;
        ok << "OK checks=" << checks << " lattice skip/full=" << skipStats.latticePoints << "/"
           << fullStats.latticePoints << " covered=" << skipStats.coveredPixels << "/" << width * height;
        outReport = ok.str();
        return true;
    }
}
