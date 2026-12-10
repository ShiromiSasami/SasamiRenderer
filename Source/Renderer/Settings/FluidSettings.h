#pragma once

#include <cstdint>

namespace SasamiEngine::Renderer::Graphics
{
    struct FluidCurrentSettings
    {
        bool  enabled = true;
        float gain = 1.0f;
        float tau = 2.0f;   // seconds
    };

    struct FluidWindWaveSettings
    {
        bool  enabled = true;
        float gain = 20.0f;
        float gust = 0.1f;
    };

    struct WaterFogSettings
    {
        bool     enabled = false;
        float    density = 1.0f;    // extinction (1/m) at the surface per unit sheet density
        float    height = 0.4f;     // m, exponential scale height above the water
        float    rate = 0.25f;      // sheet density generated per second (steady d ~ rate * tau)
        float    tau = 4.0f;        // s, dissipation time
        float    windTau = 0.5f;    // s, how fast the sheet velocity follows the wind
        float    noise = 0.7f;      // 0..1, how patchy the generation is
        uint32_t res = 128u;        // cells along the longer side of the water grid
        uint32_t jacobi = 20u;      // pressure iterations per step (rounded up to even)
    };

    enum class SmokeBuoyancyMode : uint32_t { Density = 0u, Temperature = 1u };
}
