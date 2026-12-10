#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Clouds
{
    // Periodic noise primitives for baking tiling cloud textures. Coordinates are in [0, 1)
    // per tile; `period` is the number of lattice cells per tile, so a texture sampled with
    // wrap addressing shows no seam. The lattice is hashed with `seed` (PCG-style integer hash),
    // so the same arguments always give the same value on every machine.

    // Gradient (Perlin 2002 improved) noise on a period^3 lattice, remapped to [0, 1].
    float PeriodicPerlin3(float x, float y, float z, uint32_t period, uint32_t seed);

    // Sum of `octaves` periodic Perlin octaves (frequency x2, amplitude x0.5 per octave),
    // normalised to [0, 1].
    float PeriodicPerlinFbm3(float x, float y, float z, uint32_t basePeriod, uint32_t octaves, uint32_t seed);

    // Worley 1996 F1 (distance to the nearest feature point, one point per cell) on a
    // cells^3 lattice, in cell units, clamped to [0, 1]. 1 - F1 is the "inverted" cellular
    // noise Nubis uses (bright cell centres).
    float PeriodicWorley3(float x, float y, float z, uint32_t cells, uint32_t seed);

    // 2D counterparts for the weather map.
    float PeriodicPerlin2(float x, float y, uint32_t period, uint32_t seed);
    float PeriodicPerlinFbm2(float x, float y, uint32_t basePeriod, uint32_t octaves, uint32_t seed);
    float PeriodicWorley2(float x, float y, uint32_t cells, uint32_t seed);

    // remap(v, l0, h0, l1, h1) from Schneider 2015 (linear, not clamped).
    inline float Remap(float v, float l0, float h0, float l1, float h1)
    {
        return l1 + (v - l0) * (h1 - l1) / (h0 - l0);
    }
}
