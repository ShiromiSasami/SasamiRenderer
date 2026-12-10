#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Clouds
{
    // CPU bake of the three tiling textures a Nubis-style cloud reads (Schneider 2015, "The
    // Real-time Volumetric Cloudscapes of Horizon Zero Dawn"; GPU Pro 7 ch. 4.2):
    //   shape   : size^3, Perlin-Worley base remapped by a 3-octave inverted-Worley fbm. Nubis
    //             stores the four channels (R Perlin-Worley, GBA Worley) and combines them in the
    //             shader; CreateRhiTexture3DFromData only takes one channel, so the combination
    //             remap(R, G*.625 + B*.25 + A*.125 - 1, 1, 0, 1) is done here.
    //   detail  : size^3, 3-octave inverted-Worley fbm (the high-frequency erosion noise).
    //   weather : size^2 RGBA8. R = coverage, G = cloud type (0 stratus .. 1 cumulus),
    //             B = unused (0), A = 255.
    struct CloudNoiseBakeSettings
    {
        uint32_t shapeSize = 128;
        uint32_t detailSize = 32;
        uint32_t weatherSize = 512;
        uint32_t seed = 1;
    };

    struct CloudNoiseVolumes
    {
        uint32_t shapeSize = 0;
        uint32_t detailSize = 0;
        uint32_t weatherSize = 0;
        std::vector<float> shape;        // shapeSize^3, x fastest
        std::vector<float> detail;       // detailSize^3
        std::vector<uint8_t> weather;    // weatherSize^2 * 4
        double bakeMs = 0.0;
    };

    // Runs the bake on its own threads (half the hardware threads, one z slice / row at a time).
    CloudNoiseVolumes BakeCloudNoise(const CloudNoiseBakeSettings& settings);

    // Checks the bake itself: every texel finite and in [0, 1], the periodic primitives repeat
    // across a tile edge, shape/detail are not constant. Returns a one-line report.
    bool RunCloudNoiseSelfTest(std::string& outReport);
}
