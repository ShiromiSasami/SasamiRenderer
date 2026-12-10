#pragma once

#include "Renderer/Voxel/SdfWindField.h"

#include <cstdint>

namespace SasamiEngine::inline Renderer::Voxel
{
    // The HLSL WindGustParams (Shaders/Compute/Voxel/WindGustParams.hlsli, 32 bytes): the gust part of
    // SdfWindSettings read by GustVelocity (WindGustNoise.hlsli). Embedded right after `useGusts` in the
    // StepParams of WindParticleStep_CS and MolecularBodyStep_CS (structured buffers, packed at 4 bytes).
    struct WindGustParamsGpu
    {
        float wind[3];
        float rampWidth;
        float turbulence;
        float noiseScale;
        float time;
        float maxSpeedScale;
    };
    static_assert(sizeof(WindGustParamsGpu) == 32, "WindGustParamsGpu must match the HLSL WindGustParams layout");

    // Fills `out` from `gusts` and returns 1 (the shaders' useGusts) when `gusts` is non-null with
    // turbulence != 0; otherwise leaves `out` untouched and returns 0.
    inline uint32_t FillWindGustParamsGpu(const SdfWindSettings* gusts, WindGustParamsGpu& out)
    {
        if (gusts == nullptr || gusts->turbulence == 0.0f) {
            return 0;
        }
        for (int c = 0; c < 3; ++c) {
            out.wind[c] = gusts->wind[c];
        }
        out.rampWidth = gusts->rampWidth;
        out.turbulence = gusts->turbulence;
        out.noiseScale = gusts->noiseScale;
        out.time = gusts->time;
        out.maxSpeedScale = gusts->maxSpeedScale;
        return 1;
    }
}
