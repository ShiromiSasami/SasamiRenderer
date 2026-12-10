#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Graphics
{
    // Stage TD-3e: the Yale Bright Star Catalogue (BSC5, 9110 entries, Hoffleit & Warren 1991) as distributed in
    // binary by the Harvard TDC (http://tdc-www.harvard.edu/catalogs/bsc5.html): a 28-byte header of seven int32
    // (STAR0, STAR1, STARN < 0 = J2000, STNUM, MPROP, NMAG, NBENT) followed by NBENT-byte entries
    // (float XNO, double RA, double Dec (radians), char[2] spectral type, int16 V mag * 100, float pm RA, float pm Dec).
    //
    // BuildBrightStarGrid packs it for the skybox pixel shader (StructuredBuffer<float4>, Skybox_Common.hlsli):
    //   elements [0, kStarGridWidth * kStarGridHeight / 4): cell headers, cell c in element c / 4, component c % 4,
    //     as asuint((start << 4) | count): `count` stars of that RA/Dec cell start at star element `start`
    //   then one element per star: (RA, Dec, brightness, colour class), brightest first within a cell.
    // Cells are equal steps in RA (x) and Dec (y, -pi/2 at row 0). brightness = kStarBrightnessScale *
    // 10^(-0.3 V): a softened magnitude law (the physical 0.4 would leave mag-6 stars at 1% of mag 1) so the
    // catalogue spans the same 0.03 .. 3 range as the procedural field it replaces; a look choice, not photometry.
    // Colour class from the first letter of the spectral type: 0 O (and W), 1 B, 2 A, 3 F, 4 G, 5 K, 6 M (and C, S, N).
    constexpr uint32_t kStarGridWidth = 512;
    constexpr uint32_t kStarGridHeight = 256;
    constexpr uint32_t kStarGridMaxPerCell = 15;
    constexpr float kStarBrightnessScale = 2.0f;

    struct BrightStarCatalogStats
    {
        uint32_t entries = 0;      // records in the file
        uint32_t stars = 0;        // packed (position and magnitude present)
        uint32_t skipped = 0;      // no position (the few BSC5 non-stellar records) or over kStarGridMaxPerCell
        uint32_t maxPerCell = 0;
        float brightestMagnitude = 0.0f;
    };

    // False (with `error`) when the bytes are not a J2000 BSC5-style binary catalogue.
    bool BuildBrightStarGrid(const std::vector<uint8_t>& file, std::vector<float>& outPacked,
                             BrightStarCatalogStats& stats, std::string& error);

    // Parses a synthetic three-star file and checks the packing. Returns passed checks; `failed` lists failures.
    int RunBrightStarCatalogSelfTest(std::string& failed);
}

namespace SasamiEngine { using namespace Renderer::Graphics; }
