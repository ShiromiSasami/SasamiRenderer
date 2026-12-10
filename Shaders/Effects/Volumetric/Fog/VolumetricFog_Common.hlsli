#ifndef SASAMI_VOLUMETRIC_FOG_COMMON_HLSLI
#define SASAMI_VOLUMETRIC_FOG_COMMON_HLSLI

// Shared by VolumetricFog_PS (apply / per-pixel march) and VolumetricFogInject_PS (froxel volume).
// Medium: sigma_t(h) = density * exp(-falloff * max(h - baseHeight, 0)) * noise, albedo = sigma_s / sigma_t.

#include "Shared/Common/LightCB.hlsli"
#include "Shared/Common/PunctualLightFalloff.hlsli"
#include "Raster/Lighting/PBR/PBR_LightTypes.hlsli"

cbuffer FogCB : register(b0)
{
    float4 g_fogMedium;   // x density (1/m at baseHeight), y height falloff (1/m), z baseHeight (m), w albedo
    float4 g_fogShape;    // x HG g, y max distance (m), z step count (march mode), w sun scale
    float4 g_fogAmbient;  // rgb ambient in-scatter radiance, w shadows on (1) / off (0)
    float4 g_fogView;     // x target width, y height (froxel grid in the inject pass, screen in the apply pass),
                          // z mode (0 per-pixel march, 1 froxel), w noise amount
    float4 g_fogExtra;    // x scene time (s), y point/spot light scale (VF-2, 0 = off),
                          // z extra media bits: 1 water fog sheet (FG-1; b2, t6, t7 are bound only then),
                          //   2 wind haze (FG-2; t9 is bound only then),
                          // w point/spot shadows on (VF-2b, 1/0; t8 is bound only then)
    // VF-1c temporal reprojection (inject pass only):
    row_major float4x4 g_fogPrevPV;  // previous frame's camera view-projection
    float4 g_fogPrevCamera;          // xyz previous camera position, w history weight of the new sample (0 = temporal off)
    float4 g_fogTemporal;            // x depth jitter of this frame in [0,1), y history valid (1/0),
                                     // z history rejection (VF-1c-2, 1/0),
                                     // w per-column light culling (VF-2c, 1/0; set with or without temporal)
};

Texture2D<float>         g_sceneDepth : register(t0);
Texture2DArray<float>    g_shadowMap  : register(t1);
SamplerComparisonState   g_shadowCmp  : register(s1);
// VF-2: the frame's point / spot lights (same buffers as DeferredLighting t6/t7), counts in u_lightCounts.xy.
StructuredBuffer<PointLight> g_fogPointLights : register(t4);
StructuredBuffer<SpotLight>  g_fogSpotLights  : register(t5);
// VF-2b: the local shadow atlas (spot tiles and point face blocks, ShadowMapManager), placed by
// u_spotShadowAtlasRect / u_pointShadowAtlasRect like DeferredLighting's t12 / t16.
Texture2DArray<float>    g_localShadowAtlas : register(t8);

// FG-1 water fog sheet (WaterFogSheet): 2D density on a grid over the water heightfield, and the
// heightfield itself (FluidHeightfieldSim, (height above the rest surface, velocity) per node).
cbuffer WaterFogShadeCB : register(b2)
{
    float4 g_sheetGrid;    // xy origin (x, z), z 1 / cell
    uint4  g_sheetCount;   // xy node count
    float4 g_waterGrid;    // xy origin (x, z), z 1 / cell, w rest surface y
    uint4  g_waterCount;   // xy node count, z heights bound (1/0)
    float4 g_sheetParams;  // x extinction per unit density (1/m), y 1 / scale height, z max height above the surface
};
StructuredBuffer<float4> g_sheetState  : register(t6);   // (d, ux, uz, 0)
StructuredBuffer<float2> g_waterHeight : register(t7);
// FG-2 wind haze (WindHazeField): header + 3D density, layout in WindHaze_CS.hlsl.
StructuredBuffer<float>  g_hazeField   : register(t9);

bool FogWaterSheetOn() { return ((uint)g_fogExtra.z & 1u) != 0u; }
bool FogWindHazeOn()   { return ((uint)g_fogExtra.z & 2u) != 0u; }

// Froxel grid (VF-1b). Slices are distributed exponentially in distance along the view ray
// (Wronski 2014), edge k at FROXEL_NEAR * (maxDistance / FROXEL_NEAR)^(k / FROXEL_SLICES), k >= 1;
// edge 0 is the camera. Texel k stores (in-scatter, transmittance) integrated up to edge k + 1.
static const float FROXEL_NEAR   = 1.0f;
static const float FROXEL_SLICES = 64.0f;

float FroxelEdgeDistance(float k)
{
    if (k <= 0.0f) return 0.0f;
    return FROXEL_NEAR * pow(g_fogShape.y / FROXEL_NEAR, k / FROXEL_SLICES);
}

// Continuous edge index of a distance (inverse of FroxelEdgeDistance for d >= FROXEL_NEAR).
float FroxelEdgeIndex(float d)
{
    if (d <= FROXEL_NEAR) return d / FROXEL_NEAR;
    return FROXEL_SLICES * log(d / FROXEL_NEAR) / log(g_fogShape.y / FROXEL_NEAR);
}

float FogPhaseHG(float cosTheta, float g)
{
    float g2 = g * g;
    float denom = max(1.0f + g2 - 2.0f * g * cosTheta, 1e-4f);
    return (1.0f - g2) / (4.0f * 3.14159265f * denom * sqrt(denom));
}

float FogHash(float3 p)
{
    p = frac(p * float3(443.8975f, 397.2973f, 491.1871f));
    p += dot(p, p.zxy + 19.19f);
    return frac((p.x + p.y) * p.z);
}

float FogValueNoise(float3 p)
{
    float3 i = floor(p);
    float3 f = frac(p);
    float3 u = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(lerp(FogHash(i + float3(0, 0, 0)), FogHash(i + float3(1, 0, 0)), u.x),
                     lerp(FogHash(i + float3(0, 1, 0)), FogHash(i + float3(1, 1, 0)), u.x), u.y),
                lerp(lerp(FogHash(i + float3(0, 0, 1)), FogHash(i + float3(1, 0, 1)), u.x),
                     lerp(FogHash(i + float3(0, 1, 1)), FogHash(i + float3(1, 1, 1)), u.x), u.y), u.z);
}

// Bilinear tap of a node grid; returns false outside it. `cell` is the continuous node position.
bool FogGridBilinear(float2 cell, uint2 count, out int2 i, out float2 f)
{
    i = (int2)floor(cell);
    f = cell - (float2)i;
    return all(cell >= 0.0f) && all(cell <= float2(count) - 1.0f);
}

// FG-1: extinction of the water fog sheet at p. density * d(x, z) * exp(-(y - h) / H) above the
// water surface h (rest height + wave height), 0 below it and outside the sheet; the last two
// cells toward the grid edge fade out so the sheet has no hard border.
float WaterFogSheetExtinction(float3 p)
{
    if (p.y > g_waterGrid.w + g_sheetParams.z + 1.0f) return 0.0f;   // waves stay well under 1 m
    int2 i;
    float2 f;
    const float2 sheetCell = (p.xz - g_sheetGrid.xy) * g_sheetGrid.z;
    if (!FogGridBilinear(sheetCell, g_sheetCount.xy, i, f)) return 0.0f;
    const uint2 i1 = min(uint2(i) + 1u, g_sheetCount.xy - 1u);
    const uint w = g_sheetCount.x;
    const float d = lerp(lerp(g_sheetState[i.y * w + i.x].x, g_sheetState[i.y * w + i1.x].x, f.x),
                         lerp(g_sheetState[i1.y * w + i.x].x, g_sheetState[i1.y * w + i1.x].x, f.x), f.y);
    if (d <= 1e-6f) return 0.0f;
    const float2 edge = min(sheetCell, float2(g_sheetCount.xy) - 1.0f - sheetCell);
    const float edgeFade = saturate(min(edge.x, edge.y) * 0.5f);

    float h = g_waterGrid.w;
    int2 j;
    float2 g;
    if (g_waterCount.z != 0 && FogGridBilinear((p.xz - g_waterGrid.xy) * g_waterGrid.z, g_waterCount.xy, j, g))
    {
        const uint2 j1 = min(uint2(j) + 1u, g_waterCount.xy - 1u);
        const uint ww = g_waterCount.x;
        h += lerp(lerp(g_waterHeight[j.y * ww + j.x].x, g_waterHeight[j.y * ww + j1.x].x, g.x),
                  lerp(g_waterHeight[j1.y * ww + j.x].x, g_waterHeight[j1.y * ww + j1.x].x, g.x), g.y);
    }
    const float above = p.y - h;
    if (above < 0.0f || above > g_sheetParams.z) return 0.0f;
    return g_sheetParams.x * d * edgeFade * exp(-above * g_sheetParams.y);
}

// FG-2: extinction of the wind haze at p, trilinear in the window around the camera; the outer 8 cells
// in x / z and 2 cells in y fade out so the window has no visible border.
float WindHazeExtinction(float3 p)
{
    const uint HEADER = 16;
    const float3 origin = float3(g_hazeField[0], g_hazeField[1], g_hazeField[2]);
    const uint3 count = uint3(asuint(g_hazeField[4]), asuint(g_hazeField[5]), asuint(g_hazeField[6]));
    const float3 cell = (p - origin) * g_hazeField[3];
    const float3 last = float3(count) - 1.0f;
    if (any(cell < 0.0f) || any(cell > last)) return 0.0f;
    const float3 edge = min(cell, last - cell);
    const float fade = saturate(min(edge.x, edge.z) * 0.125f) * saturate(edge.y * 0.5f);
    if (fade <= 0.0f) return 0.0f;
    const uint3 a = (uint3)floor(cell);
    const uint3 b = min(a + 1u, count - 1u);
    const float3 f = cell - (float3)a;
    const uint sx = 1u;
    const uint sy = count.x;
    const uint sz = count.x * count.y;
    const uint base = HEADER + a.z * sz + a.y * sy + a.x;
    const uint dx = (b.x - a.x) * sx;
    const uint dy = (b.y - a.y) * sy;
    const uint dz = (b.z - a.z) * sz;
    const float d = lerp(lerp(lerp(g_hazeField[base], g_hazeField[base + dx], f.x),
                              lerp(g_hazeField[base + dy], g_hazeField[base + dy + dx], f.x), f.y),
                         lerp(lerp(g_hazeField[base + dz], g_hazeField[base + dz + dx], f.x),
                              lerp(g_hazeField[base + dz + dy], g_hazeField[base + dz + dy + dx], f.x), f.y), f.z);
    return g_hazeField[7] * d * fade;
}

float SafeRayInverse(float v)
{
    return 1.0f / ((abs(v) < 1e-8f) ? ((v < 0.0f) ? -1e-8f : 1e-8f) : v);
}

// Ray interval [t0, t1] (clamped to [0, tMax]) inside the box that can hold the water fog sheet:
// the sheet grid in xz, rest surface - 1 m .. + max height + 1 m in y (the same wave margin as
// WaterFogSheetExtinction). Returns false when the ray misses it.
bool WaterFogSheetRayInterval(float3 o, float3 dir, float tMax, out float t0, out float t1)
{
    const float3 boxMin = float3(g_sheetGrid.x, g_waterGrid.w - 1.0f, g_sheetGrid.y);
    const float3 boxMax = float3(g_sheetGrid.x + float(g_sheetCount.x - 1u) / g_sheetGrid.z,
                                 g_waterGrid.w + g_sheetParams.z + 1.0f,
                                 g_sheetGrid.y + float(g_sheetCount.y - 1u) / g_sheetGrid.z);
    const float3 inv = float3(SafeRayInverse(dir.x), SafeRayInverse(dir.y), SafeRayInverse(dir.z));
    const float3 ta = (boxMin - o) * inv;
    const float3 tb = (boxMax - o) * inv;
    const float3 tNear = min(ta, tb);
    const float3 tFar = max(ta, tb);
    t0 = max(max(max(tNear.x, tNear.y), tNear.z), 0.0f);
    t1 = min(min(min(tFar.x, tFar.y), tFar.z), tMax);
    return t1 > t0;
}

float FogExtinction(float3 p)
{
    float above = max(p.y - g_fogMedium.z, 0.0f);
    float sigma = g_fogMedium.x * exp(-g_fogMedium.y * above);
    if (g_fogView.w > 0.0f)
    {
        // Two octaves of value noise, ~8 m and ~3 m features, drifting slowly along +x (look values).
        float3 q = p * 0.125f + float3(g_fogExtra.x * 0.05f, 0.0f, 0.0f);
        float n = FogValueNoise(q) * 0.65f + FogValueNoise(q * 2.7f) * 0.35f;
        sigma *= lerp(1.0f, saturate(n * 2.0f - 0.3f) * 1.6f, g_fogView.w);
    }
#if !FOG_SHEET_OUTSIDE_EXTINCTION
    if (FogWaterSheetOn())
    {
        sigma += WaterFogSheetExtinction(p);
    }
#endif
    // The haze varies over metres, so unlike the sheet it goes into the froxel volume too.
    if (FogWindHazeOn())
    {
        sigma += WindHazeExtinction(p);
    }
    return sigma;
}

float FogShadow(float3 p)
{
    if (g_fogAmbient.w < 0.5f || u_dirColor.w > 1.5f || u_vsmParams.x > 1.5f) return 1.0f;
    float4 cameraClip = mul(float4(p, 1.0f), u_cameraPV);
    float cameraDepth = cameraClip.z / max(cameraClip.w, 1e-6f);
    const int cascadeCount = max((int)(u_shadowCascadeParams.w + 0.5f), 1);
    int cascade = -1;
    [unroll]
    for (int i = 0; i < DIRECTIONAL_SHADOW_CASCADE_COUNT; ++i)
    {
        // Reverse-Z: the split list is descending.
        if (i < cascadeCount && cascade < 0 && cameraDepth >= u_shadowCascadeSplits[i]) cascade = i;
    }
    if (cascade < 0) return 1.0f;
    float4 lightPos = mul(float4(p, 1.0f), u_lightVP[cascade]);
    float3 sc = lightPos.xyz / max(lightPos.w, 1e-6f);
    float2 suv = float2(sc.x * 0.5f + 0.5f, -sc.y * 0.5f + 0.5f);
    if (any(suv < 0.0f) || any(suv > 1.0f)) return 1.0f;
    // Reverse-Z compare (GREATER_EQUAL): lit when at or in front of the caster.
    return g_shadowMap.SampleCmpLevelZero(g_shadowCmp, ShadowCascadeTexCoord(suv, cascade), sc.z + u_shadowCascadeTexelSize[cascade].z);
}

// VF-2b: one comparison tap of a local shadow atlas tile, the same projection and depth bias as
// SampleSpotShadow / SamplePointShadow (PBR_Shadow.hlsli) without the normal offset (a medium
// sample has no surface) and without the 3x3 PCF (the temporal jitter averages the edge instead).
float FogLocalShadowTap(float3 p, float4x4 lightVP, float4 rect, int face, float depthBias)
{
    if (rect.w <= 0.0f) return 1.0f;
    float4 sc = mul(float4(p, 1.0f), lightVP);
    if (sc.w <= 0.0f) return 1.0f;
    sc.xyz /= sc.w;
    const float2 uv = float2(sc.x * 0.5f + 0.5f, 0.5f - sc.y * 0.5f);
    if (any(uv < 0.0f) || any(uv > 1.0f)) return 1.0f;
    // Reverse-Z compare (GREATER_EQUAL, s1): lit when at or in front of the caster.
    return g_localShadowAtlas.SampleCmpLevelZero(g_shadowCmp, LocalShadowAtlasTexCoord(uv, rect, face), sc.z + depthBias);
}

float FogSpotShadow(float3 p, int shadowIndex)
{
    if (g_fogExtra.w < 0.5f || shadowIndex < 0 || u_spotShadowParams.z <= 0.5f) return 1.0f;
    const int i = min(shadowIndex, MAX_SPOT_SHADOWS - 1);
    return FogLocalShadowTap(p, u_spotLightVP[i], u_spotShadowAtlasRect[i], 0, u_spotShadowParams.x);
}

float FogPointShadow(float3 p, float3 lightPos, int shadowIndex)
{
    if (g_fogExtra.w < 0.5f || shadowIndex < 0 || u_pointShadowParams.z <= 0.5f) return 1.0f;
    const int i = min(shadowIndex, MAX_POINT_SHADOWS - 1);
    // Cube face of p seen from the light, 0:+X 1:-X 2:+Y 3:-Y 4:+Z 5:-Z (as SamplePointShadow).
    const float3 d = p - lightPos;
    const float3 ad = abs(d);
    int face;
    if (ad.x >= ad.y && ad.x >= ad.z)      face = (d.x >= 0.0f) ? 0 : 1;
    else if (ad.y >= ad.z)                 face = (d.y >= 0.0f) ? 2 : 3;
    else                                   face = (d.z >= 0.0f) ? 4 : 5;
    return FogLocalShadowTap(p, u_pointLightVP[i * 6 + face], u_pointShadowAtlasRect[i], face, u_pointShadowParams.x);
}

// VF-2: in-scatter from point and spot lights, the same falloff and cone as the surface lighting
// (PBR_DirectLighting.hlsli) times the HG phase (UE / Frostbite volumetric fog light injection,
// Hillaire 2015). VF-2b: shadowed through the local shadow atlas while g_fogExtra.w = 1.
// Both return the light's term before the g_fogExtra.y scale.
float3 FogPointInScatter(uint i, float3 p, float3 dir)
{
    const PointLight pl = g_fogPointLights[i];
    const float3 toL = pl.posRange.xyz - p;
    const float dist = length(toL);
    if (dist >= pl.posRange.w || dist <= 1e-4f || pl.colorIntensity.w <= 0.0f) return 0.0f;
    const float atten = PunctualLightFalloff(dist, pl.posRange.w, (uint)u_debugParams.z);
    const float shadow = FogPointShadow(p, pl.posRange.xyz, (int)pl.params.x);
    return pl.colorIntensity.rgb * (pl.colorIntensity.w * atten * shadow * FogPhaseHG(dot(dir, toL / dist), g_fogShape.x));
}

float3 FogSpotInScatter(uint i, float3 p, float3 dir)
{
    const SpotLight sl = g_fogSpotLights[i];
    const float3 toL = sl.posRange.xyz - p;
    const float dist = length(toL);
    if (dist >= sl.posRange.w || dist <= 1e-4f || sl.colorIntensity.w <= 0.0f) return 0.0f;
    const float3 L = toL / dist;
    const float cosTheta = dot(-L, normalize(sl.dirCosInner.xyz));
    const float spot = smoothstep(sl.params.x, sl.dirCosInner.w, cosTheta);
    if (spot <= 0.0f) return 0.0f;
    const float atten = PunctualLightFalloff(dist, sl.posRange.w, (uint)u_debugParams.z);
    const float shadow = FogSpotShadow(p, (int)sl.params.y);
    return sl.colorIntensity.rgb * (sl.colorIntensity.w * atten * spot * shadow * FogPhaseHG(dot(dir, L), g_fogShape.x));
}

// Every point and spot light (the march path, and the froxel inject when its column list overflows).
float3 FogPunctualInScatter(float3 p, float3 dir)
{
    float3 sum = 0.0f;
    const uint pointCount = (uint)u_lightCounts.x;
    for (uint i = 0; i < pointCount; ++i)
    {
        sum += FogPointInScatter(i, p, dir);
    }
    const uint spotCount = (uint)u_lightCounts.y;
    for (uint j = 0; j < spotCount; ++j)
    {
        sum += FogSpotInScatter(j, p, dir);
    }
    return sum * g_fogExtra.y;
}

// Sun (through the CSM) and ambient in-scatter per unit sigma_s at p for a view ray `dir`.
float3 FogSunAmbientInScatter(float3 p, float3 dir)
{
    float3 toSun = -normalize(u_dirDir.xyz);
    float3 sunRadiance = u_dirColor.rgb * u_dirDir.w * g_fogShape.w;
    return sunRadiance * (FogShadow(p) * FogPhaseHG(dot(dir, toSun), g_fogShape.x)) + g_fogAmbient.rgb;
}

// In-scattered radiance per unit sigma_s at p for a view ray `dir`.
float3 FogInScatter(float3 p, float3 dir)
{
    float3 inScatter = FogSunAmbientInScatter(p, dir);
    if (g_fogExtra.y > 0.0f)
    {
        inScatter += FogPunctualInScatter(p, dir);
    }
    return inScatter;
}

// One Hillaire 2015 step: integrates S = L * sigma_s over ds analytically.
void FogIntegrateStep(float3 p, float3 dir, float ds, inout float3 scatter, inout float transmittance)
{
    float sigmaT = FogExtinction(p);
    if (sigmaT <= 1e-7f) return;
    float3 S = FogInScatter(p, dir) * (sigmaT * g_fogMedium.w);
    float stepT = exp(-sigmaT * ds);
    scatter += transmittance * (S - S * stepT) / sigmaT;
    transmittance *= stepT;
}

// World-space view ray through a screen uv (0,0 top-left). Any finite reverse-Z depth gives a
// point on the ray; 0.5 avoids the infinite far plane.
float3 FogViewRay(float2 uv)
{
    float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    float4 h = mul(float4(ndc, 0.5f, 1.0f), u_invCameraPV);
    return normalize(h.xyz / h.w - u_cameraPos.xyz);
}

#endif // SASAMI_VOLUMETRIC_FOG_COMMON_HLSLI
