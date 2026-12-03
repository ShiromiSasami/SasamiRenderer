//
// WindGustParams.hlsli
// The gust part of Voxel::SdfWindSettings (C++ twin: Voxel::WindGustParamsGpu, WindGustParamsGpu.h, 32 bytes).
// Kept apart from WindGustNoise.hlsli so a StepParams struct can embed it before the buffers that
// WindFieldSampling.hlsli reads are declared.
//

#ifndef WIND_GUST_PARAMS_HLSLI
#define WIND_GUST_PARAMS_HLSLI

struct WindGustParams
{
    float3 wind;            // m/s, scroll direction and amplitude reference
    float  rampWidth;       // m
    float  turbulence;
    float  noiseScale;      // m
    float  time;            // s
    float  maxSpeedScale;
};

#endif
