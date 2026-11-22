#ifndef SASAMI_VOLUMETRIC_CLOUD_NOISE_TEXTURES_HLSLI
#define SASAMI_VOLUMETRIC_CLOUD_NOISE_TEXTURES_HLSLI

// Nubis-style cloud density from baked noise textures (CL-1).
// Schneider 2015, "The Real-time Volumetric Cloudscapes of Horizon Zero Dawn" (SIGGRAPH
// Advances), and GPU Pro 7 ch. 4.2: weather map coverage/type, height gradient per cloud type,
// Perlin-Worley shape remapped by coverage, Worley detail erosion that flips from wispy to
// billowy with height. The textures come from Renderer/Clouds/CloudNoiseBaker.cpp; the shape
// channels are already combined there.
// Deviations: one combined shape channel, height profiles and the coverage scale are look
// values, no curl-noise distortion, no LOD of the noise with distance.

#include "VolumetricCloud_Media.hlsli"

Texture3D<float>  g_cloudShape   : register(t0);
Texture3D<float>  g_cloudDetail  : register(t1);
Texture2D<float4> g_cloudWeather : register(t2);
SamplerState      g_cloudSampler : register(s0);

struct CloudMediaParams
{
    float  time;
    float  cover;
    float  density;
    float  windSpeed;
    float  baseAlt;
    float  topAlt;
    float  invShapeTile;
    float  invDetailTile;
    float  invWeatherTile;
    float  erosion;
    bool   textureMode;
};

float CloudRemap(float v, float l0, float h0, float l1, float h1)
{
    return l1 + (v - l0) * (h1 - l1) / (h0 - l0);
}

// Density-height gradient by cloud type (0 stratus, 0.5 stratocumulus, 1 cumulus): a smooth
// trapezoid (rise x..y, fall z..w) over the normalised layer height, after the three profiles
// of GPU Pro 7 fig. 4.9 (values by eye).
float CloudHeightGradient(float relH, float type)
{
    const float4 stratus       = float4(0.00f, 0.07f, 0.12f, 0.22f);
    const float4 stratocumulus = float4(0.00f, 0.15f, 0.35f, 0.60f);
    const float4 cumulus       = float4(0.00f, 0.10f, 0.65f, 0.95f);
    float4 a = type < 0.5f ? lerp(stratus, stratocumulus, type * 2.0f)
                           : lerp(stratocumulus, cumulus, type * 2.0f - 1.0f);
    return saturate(CloudRemap(relH, a.x, a.y, 0.0f, 1.0f)) * saturate(CloudRemap(relH, a.z, a.w, 1.0f, 0.0f));
}

// `withDetail` = false is the cheap sample used by the sun march (GPU Pro 7 also lights with
// the low-frequency shape only).
float SampleDensityTextured(float3 p, CloudMediaParams m, bool withDetail)
{
    float h = p.y;
    if (h < m.baseAlt || h > m.topAlt) return 0.0f;
    float relH = saturate((h - m.baseAlt) / (m.topAlt - m.baseAlt));

    // Wind in metres: same direction as the hash path (east + slight north).
    float3 windDir = float3(1.0f, 0.0f, 0.3f);
    float3 q = p + windDir * (m.windSpeed * m.time);

    float4 weather  = g_cloudWeather.SampleLevel(g_cloudSampler, q.xz * m.invWeatherTile, 0.0f);
    // cloudCover 0.5 = the baked map as is; higher fills the gaps, lower thins it.
    float  coverage = saturate(weather.r * m.cover * 2.0f);
    if (coverage <= 0.0f) return 0.0f;

    // Tops lean downwind (GPU Pro 7: offset the sample position along the wind with height).
    float3 shapeP = q + windDir * (relH * 600.0f);
    float shape = g_cloudShape.SampleLevel(g_cloudSampler, shapeP * m.invShapeTile, 0.0f);
    float baseCloud = shape * CloudHeightGradient(relH, weather.g);
    float withCoverage = saturate(CloudRemap(baseCloud, 1.0f - coverage, 1.0f, 0.0f, 1.0f)) * coverage;
    if (withCoverage <= 0.0f || !withDetail) return withCoverage * m.density;

    float detail = g_cloudDetail.SampleLevel(g_cloudSampler, q * m.invDetailTile, 0.0f);
    // Wispy at the base, billowy higher up.
    float modifier = lerp(detail, 1.0f - detail, saturate(relH * 10.0f));
    float eroded = saturate(CloudRemap(withCoverage, modifier * m.erosion, 1.0f, 0.0f, 1.0f));
    return eroded * m.density;
}

// Density source switch: texture mode, else the old hash FBM + Worley (unchanged).
float SampleCloudDensity(float3 p, CloudMediaParams m, bool withDetail)
{
    if (m.textureMode) return SampleDensityTextured(p, m, withDetail);
    return SampleDensity(p, m.time, m.cover, m.density, m.windSpeed, m.baseAlt, m.topAlt);
}

float CloudSunTransmittance(float3 pos, float3 sunDir, CloudMediaParams m)
{
    if (!m.textureMode)
    {
        return SunTransmittance(pos, sunDir, m.time, m.cover, m.density, m.windSpeed, m.baseAlt, m.topAlt);
    }
    // Same 8 steps over 1500 m as the hash path, cheap samples.
    const int   kShadowSteps = 8;
    const float kShadowRange = 1500.0f;
    const float kStep        = kShadowRange / float(kShadowSteps);
    float tau = 0.0f;
    [unroll] for (int i = 0; i < kShadowSteps; ++i)
    {
        float3 sp = pos + sunDir * (float(i) + 0.5f) * kStep;
        tau += CloudExtinction(SampleDensityTextured(sp, m, false)) * kStep;
    }
    return exp(-tau);
}

#endif // SASAMI_VOLUMETRIC_CLOUD_NOISE_TEXTURES_HLSLI
