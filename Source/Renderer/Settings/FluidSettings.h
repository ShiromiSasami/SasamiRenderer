#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Settings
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

    struct WaterFogStats
    {
        uint32_t countX = 0u;
        uint32_t countZ = 0u;
        float    cellSize = 0.0f;
        uint64_t steps = 0u;
    };

    // FG-2 wind haze (WindHazeField): a coarse 3D density window around the camera carried by the wind.
    struct WindHazeSettings
    {
        bool     enabled = false;
        float    density = 0.02f;   // extinction (1/m) per unit haze density
        float    rate = 0.25f;      // density generated per second near the base (steady d ~ rate * tau)
        float    tau = 8.0f;        // s, dissipation time
        float    noise = 0.7f;      // 0..1, how patchy the generation is
        float    height = 8.0f;     // m, scale height of the generation above base
        float    base = 0.0f;       // m, generation is full below this height
        float    cell = 2.0f;       // m, cell size
        uint32_t res = 64u;         // cells along x and z
        uint32_t layers = 16u;      // cells along y
    };

    struct WindHazeStats
    {
        uint32_t countX = 0u;
        uint32_t countY = 0u;
        uint32_t countZ = 0u;
        float    cellSize = 0.0f;
        float    origin[3] = {0.0f, 0.0f, 0.0f};
        uint64_t steps = 0u;
    };

    enum class SmokeBuoyancyMode : uint32_t { Density = 0u, Temperature = 1u };
}
