#ifndef SASAMI_VOLUMETRIC_FOG_COMMON_HLSLI
#define SASAMI_VOLUMETRIC_FOG_COMMON_HLSLI

// Shared by VolumetricFog_PS (apply / per-pixel march) and VolumetricFogInject_PS (froxel volume).
// Medium: sigma_t(h) = density * exp(-falloff * max(h - baseHeight, 0)) * noise, albedo = sigma_s / sigma_t.

#include "Shared/Common/LightCB.hlsli"

cbuffer FogCB : register(b0)
{
    float4 g_fogMedium;   // x density (1/m at baseHeight), y height falloff (1/m), z baseHeight (m), w albedo
    float4 g_fogShape;    // x HG g, y max distance (m), z step count (march mode), w sun scale
    float4 g_fogAmbient;  // rgb ambient in-scatter radiance, w shadows on (1) / off (0)
    float4 g_fogView;     // x target width, y height (froxel grid in the inject pass, screen in the apply pass),
                          // z mode (0 per-pixel march, 1 froxel), w noise amount
    float4 g_fogExtra;    // x scene time (s), yzw reserved
};

Texture2D<float>         g_sceneDepth : register(t0);
Texture2DArray<float>    g_shadowMap  : register(t1);
SamplerComparisonState   g_shadowCmp  : register(s1);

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
    return g_shadowMap.SampleCmpLevelZero(g_shadowCmp, float3(suv, cascade), sc.z + u_shadowCascadeTexelSize[cascade].z);
}

// In-scattered radiance per unit sigma_s at p for a view ray `dir`.
float3 FogInScatter(float3 p, float3 dir)
{
    float3 toSun = -normalize(u_dirDir.xyz);
    float3 sunRadiance = u_dirColor.rgb * u_dirDir.w * g_fogShape.w;
    return sunRadiance * (FogShadow(p) * FogPhaseHG(dot(dir, toSun), g_fogShape.x)) + g_fogAmbient.rgb;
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
