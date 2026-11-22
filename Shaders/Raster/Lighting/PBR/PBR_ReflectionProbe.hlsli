#ifndef PBR_REFLECTION_PROBE_HLSLI
#define PBR_REFLECTION_PROBE_HLSLI

// Box-projected reflection probes (parallax-corrected cubemaps), RP-1/RP-2.
// Box projection: Lagarde & Zanuttini 2012, "Local Image-based Lighting With Parallax-corrected Cubemap".
// EnvBRDFApprox: Karis 2014, "Physically Based Shading on Mobile". Used because the BRDF LUT is only
// loaded together with an environment IBL.
// Requires the includer to declare the LinearWrap sampler.
// Layout = ReflectionProbeGpuData (Source/Renderer/GI/ReflectionProbeSet.h): probes sorted smallest box
// first; per probe boxMin.xyz + .w = cube array slot, boxMax.xyz + .w = fade distance (m),
// position.xyz + .w = intensity. g_rpHeader.x = probe count (0 = off), .y = prefilter max mip.

#define REFLECTION_PROBE_MAX 8

struct ReflectionProbeData
{
    float4 boxMin;
    float4 boxMax;
    float4 position;
};

cbuffer ReflectionProbeCB : register(b4)
{
    float4 g_rpHeader;
    ReflectionProbeData g_rpProbes[REFLECTION_PROBE_MAX];
};

TextureCubeArray ReflectionProbeTex : register(t22);

float3 ReflectionProbeBoxProject(ReflectionProbeData probe, float3 p, float3 r)
{
    const float3 firstPlane = (probe.boxMax.xyz - p) / r;
    const float3 secondPlane = (probe.boxMin.xyz - p) / r;
    const float3 furthest = max(firstPlane, secondPlane);
    const float t = min(min(furthest.x, furthest.y), furthest.z);
    return p + r * t - probe.position.xyz;
}

float ReflectionProbeWeight(ReflectionProbeData probe, float3 p)
{
    if (any(p < probe.boxMin.xyz) || any(p > probe.boxMax.xyz)) {
        return 0.0;
    }
    const float3 toMin = p - probe.boxMin.xyz;
    const float3 toMax = probe.boxMax.xyz - p;
    const float3 nearest = min(toMin, toMax);
    const float d = min(min(nearest.x, nearest.y), nearest.z);
    const float fade = probe.boxMax.w;
    return fade > 0.0 ? saturate(d / fade) : 1.0;
}

float3 EnvBrdfApprox(float3 F0, float roughness, float NdotV)
{
    const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
    const float4 r = roughness * c0 + c1;
    const float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
    const float2 AB = float2(-1.04, 1.04) * a004 + r.zw;
    return F0 * AB.x + AB.y;
}

// Front-to-back composite of every probe covering worldPos, then `fallback` (the sky IBL specular) for
// the weight that is left: each probe takes weight * remaining, as UE's reflection capture loop does.
float3 EvaluateReflectionProbesSpecular(float3 worldPos, float3 N, float3 V, float3 F0, float roughness,
                                        float specularOcclusion, float3 fallback)
{
    const uint count = (uint)g_rpHeader.x;
    if (count == 0) {
        return fallback;
    }
    const float3 R = reflect(-V, N);
    const float mip = saturate(roughness) * g_rpHeader.y;
    const float3 brdf = EnvBrdfApprox(F0, roughness, saturate(dot(N, V))) * specularOcclusion;
    float3 sum = 0.0;
    float remaining = 1.0;
    [loop]
    for (uint i = 0; i < count && i < REFLECTION_PROBE_MAX; ++i) {
        const ReflectionProbeData probe = g_rpProbes[i];
        const float w = ReflectionProbeWeight(probe, worldPos) * remaining;
        if (w > 0.0) {
            const float3 dir = ReflectionProbeBoxProject(probe, worldPos, R);
            const float3 radiance = ReflectionProbeTex.SampleLevel(LinearWrap, float4(dir, probe.boxMin.w), mip).rgb;
            sum += radiance * brdf * probe.position.w * w;
            remaining -= w;
            if (remaining <= 0.0) {
                break;
            }
        }
    }
    return sum + fallback * remaining;
}

#endif
