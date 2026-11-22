// Specular prefilter of the sky cubemap for one roughness (one destination mip per dispatch).
//
// GPU twin of RendererMathUtility::GeneratePrefilterCubemapFromEquirect: GGX importance sampling with
// N = V = R, sample count g_filter.w, source mip from the sample PDF (Colbert & Krivanek 2007, GPU Gems 3
// ch.20; Karis 2013): lod = 0.5*log2(omegaS/omegaP) + 1, omegaS = 1/(N*pdf), omegaP = texel solid angle
// of the source cube base level (4*pi / (6*face^2)).

#include "Compute/Sky/AtmosphereCommon.hlsli"

RWTexture2DArray<float4> g_output : register(u0);

[numthreads(8, 8, 1)]
void CSMain(uint3 tid : SV_DispatchThreadID)
{
    if (tid.x >= g_size.x || tid.y >= g_size.y) {
        return;
    }

    const uint face = tid.z + g_size.w;
    const float3 n = CubemapTexelDirection(face, tid.x, tid.y, g_size.x);
    const float3 v = n;

    const float ggxRoughness = max(g_filter.x, 0.04f);
    const float alpha = ggxRoughness * ggxRoughness;
    const float a2 = alpha * alpha;
    const uint count = max(uint(g_filter.w), 1u);
    const float srcFace = max(g_filter.z, 1.0f);
    const float omegaP = 4.0f * kPi / (6.0f * srcFace * srcFace);
    const float maxLod = max(g_filter.y - 1.0f, 0.0f);

    float3 acc = float3(0.0f, 0.0f, 0.0f);
    float weight = 0.0f;
    [loop]
    for (uint i = 0; i < count; ++i) {
        const float2 xi = Hammersley(i, count);
        const float3 h = ImportanceSampleGGX(xi, ggxRoughness, n);
        const float vDotH = max(dot(v, h), 0.0f);
        const float3 l = normalize(h * (2.0f * vDotH) - v);
        const float nDotL = max(dot(n, l), 0.0f);
        if (nDotL > 0.0f) {
            const float nDotH = max(dot(n, h), 0.0f);
            const float denom = nDotH * nDotH * (a2 - 1.0f) + 1.0f;
            const float d = a2 / max(kPi * denom * denom, 1e-12f);
            const float pdf = d * nDotH / max(4.0f * vDotH, 1e-6f);
            const float omegaS = 1.0f / (float(count) * max(pdf, 1e-12f));
            const float lod = clamp(0.5f * log2(omegaS / omegaP) + 1.0f, 0.0f, maxLod);
            acc += g_skyCube.SampleLevel(g_linearClamp, l, lod).rgb * nDotL;
            weight += nDotL;
        }
    }

    if (weight > 1e-6f) {
        acc *= 1.0f / weight;
    } else {
        acc = float3(0.0f, 0.0f, 0.0f);
    }

    g_output[uint3(tid.x, tid.y, face)] = float4(acc, 1.0f);
}
