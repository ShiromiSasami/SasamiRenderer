// Sky cubemap mip 0: the sky-view LUT, a ground term below the horizon, and procedural stars.
//
// Above the horizon the direction is looked up in the sky-view LUT (manual bilinear with Load: wrap in
// azimuth, clamp in elevation). Below it the horizon sky fades into a Lambertian ground lit by sun and
// moon over g_stars.z (same blend as the CPU reference). Stars are a hashed grid of gaussian dots on the
// celestial sphere, attenuated by the transmittance to the top of the atmosphere.

#include "Compute/Sky/AtmosphereCommon.hlsli"

RWTexture2DArray<float4> g_output : register(u0);

static const float kStarCellSize = 0.02f;

float3 SampleSkyView(float3 dir)
{
    uint width;
    uint height;
    g_skyViewLut.GetDimensions(width, height);

    const float2 uv = SkyViewDirToUv(dir);
    const float x = uv.x * float(width) - 0.5f;
    const float y = uv.y * float(height) - 0.5f;
    const float x0 = floor(x);
    const float y0 = floor(y);
    const float fx = x - x0;
    const float fy = y - y0;

    const int w = int(width);
    const int h = int(height);
    const int ix0 = ((int(x0) % w) + w) % w;
    const int ix1 = (ix0 + 1) % w;
    const int iy0 = clamp(int(y0), 0, h - 1);
    const int iy1 = clamp(int(y0) + 1, 0, h - 1);

    const float3 c00 = g_skyViewLut.Load(int3(ix0, iy0, 0)).rgb;
    const float3 c10 = g_skyViewLut.Load(int3(ix1, iy0, 0)).rgb;
    const float3 c01 = g_skyViewLut.Load(int3(ix0, iy1, 0)).rgb;
    const float3 c11 = g_skyViewLut.Load(int3(ix1, iy1, 0)).rgb;
    return lerp(lerp(c00, c10, fx), lerp(c01, c11, fx), fy);
}

// PCG4D (Jarzynski & Olano 2020, "Hash Functions for GPU Rendering").
uint4 Pcg4D(uint4 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.w;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.w += v.y * v.z;
    v ^= v >> 16u;
    v.x += v.y * v.w;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.w += v.y * v.z;
    return v;
}

float4 ToUnitFloat4(uint4 h)
{
    return float4(h >> 8u) * (1.0f / 16777216.0f);
}

float3 RotateAboutAxis(float3 v, float3 axis, float angle)
{
    const float c = cos(angle);
    const float s = sin(angle);
    return v * c + cross(axis, v) * s + axis * (dot(axis, v) * (1.0f - c));
}

float3 StarLight(float3 dir, float faceSize)
{
    const float3 celestial = RotateAboutAxis(dir, normalize(g_starAxis.xyz), -g_stars.y);
    const int3 cell = int3(floor(celestial / kStarCellSize));
    const uint3 cellBits = asuint(cell);
    const float4 h = ToUnitFloat4(Pcg4D(uint4(cellBits, 0u)));
    if (h.x >= 0.25f) {
        return float3(0.0f, 0.0f, 0.0f);
    }

    const float4 h2 = ToUnitFloat4(Pcg4D(uint4(cellBits, 1u)));
    const float3 position = normalize((float3(cell) + 0.5f + (h.yzw - 0.5f) * 0.6f) * kStarCellSize);
    const float a = length(celestial - position);
    const float sigma = 0.75f * (2.0f / faceSize);
    const float intensity = g_stars.x * (0.02f + 2.0f * pow(h2.x, 8.0f));
    const float3 colour = lerp(float3(1.0f, 0.85f, 0.7f), float3(0.75f, 0.85f, 1.0f), h2.y);
    const float falloff = exp(-(a / sigma) * (a / sigma));
    const float3 transmittance = GetTransmittanceToTop(kBottomRadius + g_moonIllum.w, dir.y);
    return intensity * colour * falloff * transmittance;
}

// Sun and moon discs (same as the CPU bake): radiance E / (pi r^2), capped at E * g_starAxis.w, with a one-texel
// soft edge, seen through the atmosphere along the view. r = g_stars.w (rad). g_starAxis.w < 0: the moon is
// drawn per pixel by the skybox (TD-4a), so only the sun disc goes into the cube.
float3 LightDiscs(float3 dir, float faceSize)
{
    const float radius = g_stars.w;
    if (radius <= 0.0f || dir.y < 0.0f) {
        return float3(0.0f, 0.0f, 0.0f);
    }
    const float texelAngle = 2.0f / faceSize;
    const float discCos = cos(radius);
    const float edgeCos = cos(radius + texelAngle);
    const float perIlluminance = min(1.0f / (kPi * radius * radius), abs(g_starAxis.w));
    const uint discCount = g_starAxis.w < 0.0f ? 1u : 2u;
    const float3 toLight[2] = { g_sun.xyz, g_moon.xyz };
    const float3 illuminance[2] = { g_sunIllum.rgb, g_moonIllum.rgb };
    float3 disc = float3(0.0f, 0.0f, 0.0f);
    for (uint k = 0; k < discCount; ++k) {
        const float c = dot(dir, toLight[k]);
        if (c > edgeCos) {
            const float edge = saturate((c - edgeCos) / max(discCos - edgeCos, 1e-7f));
            disc += illuminance[k] * perIlluminance * edge;
        }
    }
    return disc * GetTransmittanceToTop(kBottomRadius + g_moonIllum.w, dir.y);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= g_size.x || tid.y >= g_size.y) {
        return;
    }

    const uint face = tid.z;
    const float3 dir = CubemapTexelDirection(face, tid.x, tid.y, g_size.x);

    float3 radiance;
    if (dir.y >= 0.0f) {
        radiance = SampleSkyView(dir);
    } else {
        const float phi = atan2(dir.z, dir.x);
        const float3 horizon = SampleSkyView(float3(cos(phi), 0.0f, sin(phi)));

        const float viewerR = kBottomRadius + g_moonIllum.w;
        const float3 toLight[2] = { g_sun.xyz, g_moon.xyz };
        const float3 illuminance[2] = { g_sunIllum.rgb, g_moonIllum.rgb };
        float3 ground = float3(0.0f, 0.0f, 0.0f);
        [unroll]
        for (uint k = 0; k < 2; ++k) {
            const float muL = toLight[k].y;
            ground += illuminance[k] * GetTransmittanceToTop(viewerR, muL) * PlanetShadow(viewerR, muL) * max(muL, 0.0f);
        }
        ground *= g_moon.w / kPi;

        const float f = min(1.0f, -dir.y / max(g_stars.z, 1e-4f));
        const float w = f * f * (3.0f - 2.0f * f);
        radiance = horizon * (1.0f - w) + ground * w;
    }

    if (g_stars.x > 0.0f && dir.y > 0.0f) {
        radiance += StarLight(dir, float(g_size.x));
    }

    radiance += LightDiscs(dir, float(g_size.x));
    g_output[uint3(tid.x, tid.y, face)] = float4(radiance, 1.0f);
}
