//
// SWRT_ReSTIR_GI_CS.hlsl
// ReSTIR GI (Ouyang et al. 2021, "ReSTIR GI: Path Resampling for Real-Time Path Tracing") for the
// raster deferred lighting: SwrtReSTIRGIRenderPass, read by DeferredLighting_PS at t24.
//
// A sample is a secondary surface point x2 (with its normal n2) and the radiance Lo leaving x2 towards
// the visible point x1. Target function p_hat = luminance(Lo) * cos(theta) at the receiving pixel.
//
// CS_ReSTIRGI_Temporal: one cosine-distributed SWRT ray per pixel from the GBuffer point gives the
//   initial sample (source pdf cos/pi). Lo at a hit = diffuse/pi * sun (shadow ray, micro shadowing)
//   + diffuse * flat sky ambient * baked occlusion + emissive; a miss stores the flat sky ambient as the
//   radiance of a point kSkyDistance away. The pixel's reservoir from last frame (reprojected with
//   prevVP, rejected when the surface normal / position does not match) is merged with M capped.
// CS_ReSTIRGI_Spatial: merges the pixel's temporal reservoir with N random neighbours inside a
//   radius, each scaled by the solid-angle Jacobian of moving the receiver, then casts one visibility
//   ray to the selected sample. Writes E/pi = Lo * cos * W / pi (rgb), M (a) to the output texture.
//   M is normalised by 1/M (the paper's biased combine plus a final visibility ray, no 1/Z MIS).
//
// Bindings (SWRT ReSTIR root signature):
//   b0  : ReSTIRFrameConstants (prevVP = last frame's camera view-projection for this pass;
//         cbPad0 = history valid, cbPad1 = max M, cbPad2[0] = spatial sample count,
//         stepWidth = spatial radius in pixels, phiNormal = min normal cos, phiDepth = max relative
//         position difference)
//   t0-t5 : BVH SRVs
//   t6  : g_gbuffer (raster GBufferNormal: xyz = N*0.5+0.5, w = camera distance, <= 0 is sky)
//   t14 : g_giReservoirIn  (Temporal: last frame's temporal reservoirs; Spatial: this frame's)
//   u3  : g_giReservoirOut (Temporal only)
//   u0  : g_giOut          (Spatial only, R16G16B16A16_FLOAT)
//

#include "RayTracing/SWRT/SWRT_Common.hlsli"
#include "RayTracing/SWRT/SWRT_Reservoir.hlsli"
#include "Shared/Common/MicroShadowing.hlsli"

cbuffer ReSTIRFrameConstants : register(b0)
{
    row_major float4x4 g_invVP;
    row_major float4x4 g_prevVP;
    float3 g_cameraPos;
    float  g_tMin;
    uint   g_renderWidth;
    uint   g_renderHeight;
    uint   g_frameIndex;
    uint   g_reservoirWidth;
    float  g_temporalAlpha;
    float  g_phiColor;
    float  g_phiNormal;
    float  g_phiDepth;
    float  g_stepWidth;
    float  g_maxSurfaceRoughness;
    float  g_maxPrimaryHitDistance;
    float  g_minReflectionEnergy;
    float3 g_dirLightDir;
    float  g_dirLightIntensity;
    float3 g_dirLightColor;
    float  g_microShadowStrength;
    float3 g_ambientColor;
    float  g_ambientIntensity;
    uint   g_pointLightCount;
    uint   g_spotLightCount;
    uint   g_historyValid;         // cbPad0
    uint   g_maxM;                 // cbPad1
    uint   g_punctualLightFalloff; // offset 256
    uint   g_spatialSamples;       // cbPad2[0]
};

// 48 bytes; GpuSoftwareRayTracer::kReSTIRGIReservoirStride must match.
struct GIReservoir
{
    float3 x2;     // sample point (secondary hit, or a point kSkyDistance away for a miss)
    float  W;      // unbiased contribution weight
    float3 x1;     // receiving point (the pixel's surface) the reservoir was built for
    uint   M;
    uint2  loHalf; // Lo as f16 rgb
    uint   n2Oct;  // sample normal, octahedral f16x2
    uint   n1Oct;  // receiving normal, octahedral f16x2
};

Texture2D<float4> g_gbuffer : register(t6);
StructuredBuffer<GIReservoir>   g_giReservoirIn  : register(t14);
RWStructuredBuffer<GIReservoir> g_giReservoirOut : register(u3);
RWTexture2D<float4>             g_giOut          : register(u0);

static const float kPi = 3.14159265f;
static const float kSkyDistance = 1000.0f;   // also the GI ray length
static const float kHalfMax = 65000.0f;

float Luminance(float3 c) { return dot(c, float3(0.2126f, 0.7152f, 0.0722f)); }

uint PackOct(float3 n)
{
    n /= (abs(n.x) + abs(n.y) + abs(n.z));
    float2 p = n.xy;
    if (n.z < 0.0f)
        p = (1.0f - abs(n.yx)) * float2(n.x >= 0.0f ? 1.0f : -1.0f, n.y >= 0.0f ? 1.0f : -1.0f);
    return f32tof16(p.x) | (f32tof16(p.y) << 16);
}

float3 UnpackOct(uint v)
{
    float2 p = float2(f16tof32(v & 0xFFFFu), f16tof32(v >> 16));
    float3 n = float3(p, 1.0f - abs(p.x) - abs(p.y));
    if (n.z < 0.0f)
        n.xy = (1.0f - abs(n.yx)) * float2(n.x >= 0.0f ? 1.0f : -1.0f, n.y >= 0.0f ? 1.0f : -1.0f);
    return normalize(n);
}

uint2 PackLo(float3 c)
{
    c = min(max(c, 0.0f), kHalfMax);
    return uint2(f32tof16(c.r) | (f32tof16(c.g) << 16), f32tof16(c.b));
}

float3 UnpackLo(uint2 v)
{
    return float3(f16tof32(v.x & 0xFFFFu), f16tof32(v.x >> 16), f16tof32(v.y & 0xFFFFu));
}

GIReservoir EmptyGIReservoir()
{
    GIReservoir r;
    r.x2 = 0.0f; r.W = 0.0f; r.x1 = 0.0f; r.M = 0u;
    r.loHalf = uint2(0u, 0u); r.n2Oct = 0u; r.n1Oct = 0u;
    return r;
}

float3 ReconstructWorldPos(uint2 pixel, float linearDepth)
{
    float ndcX =  ((float(pixel.x) + 0.5f) / float(g_renderWidth))  * 2.0f - 1.0f;
    float ndcY = -((float(pixel.y) + 0.5f) / float(g_renderHeight)) * 2.0f + 1.0f;
    // Reverse-Z: far plane is NDC z = 0.
    float4 viewRayH = mul(float4(ndcX, ndcY, 0.0f, 1.0f), g_invVP);
    float3 viewRay  = normalize(viewRayH.xyz / viewRayH.w - g_cameraPos);
    return g_cameraPos + viewRay * linearDepth;
}

// p_hat at a receiver (x1, n1) for a sample (x2, Lo).
float TargetPdf(float3 x1, float3 n1, float3 x2, float3 lo)
{
    float3 d = x2 - x1;
    float len2 = dot(d, d);
    if (len2 <= 1e-12f) return 0.0f;
    return Luminance(lo) * max(dot(n1, d * rsqrt(len2)), 0.0f);
}

// Radiance leaving the hit towards the ray origin (single bounce; no punctual lights, no probe bounce).
float3 ShadeGIHit(HitResult hit, float3 x2, float3 n2)
{
    GpuInstanceInfo inst = g_instances[hit.instanceIndex];
    GpuMaterial mat = g_materials[inst.materialIndex];
    float3 diffuse = SWRT_MaterialDiffuseReflectance(mat);
    float occlusion = saturate(mat.occlusion);

    float3 lo = mat.emissive + diffuse * g_ambientColor * g_ambientIntensity * occlusion;
    float3 L = normalize(g_dirLightDir);
    float NdotL = dot(n2, L);
    if (NdotL > 0.0f && g_dirLightIntensity > 0.0f &&
        !TraceAnyHit(OffsetRay(x2, n2), L, 0.0f, kSkyDistance))
    {
        lo += diffuse / kPi * g_dirLightColor * g_dirLightIntensity * NdotL
            * ComputeMicroShadowing(NdotL, occlusion, g_microShadowStrength);
    }
    return lo;
}

// Weighted reservoir update on a GIReservoir; wSum is carried separately during the merge.
void MergeSample(inout GIReservoir r, inout float wSum, inout float selectedPhat,
                 GIReservoir candidate, float weight, float phat, float u)
{
    wSum += weight;
    if (weight > 0.0f && u * wSum <= weight)
    {
        r.x2 = candidate.x2;
        r.loHalf = candidate.loHalf;
        r.n2Oct = candidate.n2Oct;
        selectedPhat = phat;
    }
}

[numthreads(16, 16, 1)]
void CS_ReSTIRGI_Temporal(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_renderWidth || id.y >= g_renderHeight) return;
    const uint index = id.y * g_renderWidth + id.x;

    float4 gbuf = g_gbuffer[id.xy];
    if (gbuf.w <= 0.0f)
    {
        g_giReservoirOut[index] = EmptyGIReservoir();
        return;
    }
    float3 N  = normalize(gbuf.xyz * 2.0f - 1.0f);
    float3 x1 = ReconstructWorldPos(id.xy, gbuf.w);
    uint rng = ReSTIRSeed(id.xy, g_frameIndex, 11u);

    // ---- Initial sample: cosine-distributed direction, pdf = cos / pi ----
    float u1 = Rand01(rng);
    float u2 = Rand01(rng);
    float r  = sqrt(u1);
    float phi = 2.0f * kPi * u2;
    float3 dir = TangentToWorld(float3(r * cos(phi), r * sin(phi), sqrt(max(1.0f - u1, 0.0f))), N);
    float cosTheta = dot(N, dir);

    GIReservoir initial = EmptyGIReservoir();
    float3 origin = OffsetRay(x1, N);
    HitResult hit = TraceClosestHit(origin, dir, g_tMin, kSkyDistance);
    float3 lo;
    if (hit.hit)
    {
        initial.x2 = origin + dir * hit.t;
        float3 n2 = GetWorldNormal(hit);
        if (dot(n2, dir) > 0.0f) n2 = -n2;
        initial.n2Oct = PackOct(n2);
        lo = ShadeGIHit(hit, initial.x2, n2);
    }
    else
    {
        initial.x2 = origin + dir * kSkyDistance;
        initial.n2Oct = PackOct(-dir);
        lo = g_ambientColor * g_ambientIntensity;
    }
    initial.loHalf = PackLo(lo);
    lo = UnpackLo(initial.loHalf);  // p_hat must see the stored value

    GIReservoir res = EmptyGIReservoir();
    float wSum = 0.0f;
    float selectedPhat = 0.0f;
    {
        const float pdf = max(cosTheta, 1e-4f) / kPi;
        const float phat = TargetPdf(x1, N, initial.x2, lo);
        MergeSample(res, wSum, selectedPhat, initial, phat / pdf, phat, Rand01(rng));
        res.M = 1u;
    }

    // ---- Temporal reuse: last frame's reservoir at the reprojected pixel ----
    if (g_historyValid != 0u)
    {
        float4 prevClip = mul(float4(x1, 1.0f), g_prevVP);
        if (prevClip.w > 1e-6f)
        {
            float2 ndc = prevClip.xy / prevClip.w;
            float2 uv  = float2(ndc.x * 0.5f + 0.5f, 0.5f - ndc.y * 0.5f);
            int2 prevPixel = int2(floor(uv * float2(g_renderWidth, g_renderHeight)));
            if (all(prevPixel >= 0) && prevPixel.x < (int)g_renderWidth && prevPixel.y < (int)g_renderHeight)
            {
                GIReservoir prev = g_giReservoirIn[prevPixel.y * g_renderWidth + prevPixel.x];
                const float cameraDistance = gbuf.w;
                bool similar = prev.M > 0u
                    && dot(UnpackOct(prev.n1Oct), N) >= g_phiNormal
                    && length(prev.x1 - x1) <= g_phiDepth * cameraDistance;
                if (similar)
                {
                    const uint prevM = min(prev.M, g_maxM);
                    const float phat = TargetPdf(x1, N, prev.x2, UnpackLo(prev.loHalf));
                    MergeSample(res, wSum, selectedPhat, prev, phat * prev.W * float(prevM), phat, Rand01(rng));
                    res.M += prevM;
                }
            }
        }
    }

    res.W = (selectedPhat > 0.0f) ? min(wSum / (float(res.M) * selectedPhat), kHalfMax) : 0.0f;
    if (!isfinite(res.W)) res.W = 0.0f;
    res.x1 = x1;
    res.n1Oct = PackOct(N);
    g_giReservoirOut[index] = res;
}

[numthreads(16, 16, 1)]
void CS_ReSTIRGI_Spatial(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_renderWidth || id.y >= g_renderHeight) return;

    float4 gbuf = g_gbuffer[id.xy];
    if (gbuf.w <= 0.0f)
    {
        g_giOut[id.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    float3 N  = normalize(gbuf.xyz * 2.0f - 1.0f);
    float3 x1 = ReconstructWorldPos(id.xy, gbuf.w);
    uint rng = ReSTIRSeed(id.xy, g_frameIndex, 13u);

    GIReservoir own = g_giReservoirIn[id.y * g_renderWidth + id.x];
    GIReservoir res = EmptyGIReservoir();
    float wSum = 0.0f;
    float selectedPhat = 0.0f;
    uint M = 0u;
    if (own.M > 0u)
    {
        const float phat = TargetPdf(x1, N, own.x2, UnpackLo(own.loHalf));
        MergeSample(res, wSum, selectedPhat, own, phat * own.W * float(own.M), phat, Rand01(rng));
        M += own.M;
    }

    for (uint k = 0u; k < g_spatialSamples; ++k)
    {
        float angle = 2.0f * kPi * Rand01(rng);
        float radius = g_stepWidth * sqrt(Rand01(rng));
        int2 q = int2(id.xy) + int2(round(float2(cos(angle), sin(angle)) * radius));
        if (any(q < 0) || q.x >= (int)g_renderWidth || q.y >= (int)g_renderHeight || all(q == int2(id.xy)))
            continue;
        float4 gq = g_gbuffer[q];
        if (gq.w <= 0.0f) continue;
        if (dot(normalize(gq.xyz * 2.0f - 1.0f), N) < g_phiNormal) continue;
        if (abs(gq.w - gbuf.w) > g_phiDepth * gbuf.w) continue;

        GIReservoir nb = g_giReservoirIn[q.y * g_renderWidth + q.x];
        if (nb.M == 0u || nb.W <= 0.0f) continue;

        // Jacobian of moving the receiver from x1_q to x1 (solid angle at the receiver):
        // |cos phi_r| / |cos phi_q| * |x1_q - x2|^2 / |x1_r - x2|^2, phi = angle at x2 between n2 and
        // the direction to the receiver (Ouyang et al. 2021, eq. 11).
        const float3 n2 = UnpackOct(nb.n2Oct);
        const float3 toQ = nb.x1 - nb.x2;
        const float3 toR = x1 - nb.x2;
        const float distQ2 = dot(toQ, toQ);
        const float distR2 = dot(toR, toR);
        const float cosQ = abs(dot(n2, toQ * rsqrt(max(distQ2, 1e-12f))));
        const float cosR = abs(dot(n2, toR * rsqrt(max(distR2, 1e-12f))));
        if (cosQ <= 1e-4f || distR2 <= 1e-12f) continue;
        const float jacobian = (cosR / cosQ) * (distQ2 / distR2);
        // Large Jacobians come from grazing or very close samples and only add fireflies (RTXDI rejects
        // outside [1/10, 10] for the same reason).
        if (jacobian > 10.0f || jacobian < 0.1f) continue;

        const float phat = TargetPdf(x1, N, nb.x2, UnpackLo(nb.loHalf));
        MergeSample(res, wSum, selectedPhat, nb, phat * nb.W * float(nb.M) * jacobian, phat, Rand01(rng));
        M += nb.M;
    }

    float W = (selectedPhat > 0.0f && M > 0u) ? wSum / (float(M) * selectedPhat) : 0.0f;
    if (!isfinite(W)) W = 0.0f;

    // Visibility of the selected sample from this pixel. Neighbour samples were traced from another
    // receiver and history samples from last frame's, so the one ray is cast whatever the source.
    if (W > 0.0f)
    {
        float3 d = res.x2 - x1;
        float dist = length(d);
        if (dist > 1e-3f && TraceAnyHit(OffsetRay(x1, N), d / dist, 0.0f, dist * 0.999f))
            W = 0.0f;
    }

    float3 E = 0.0f;
    if (W > 0.0f)
    {
        float3 d = res.x2 - x1;
        float cosTheta = max(dot(N, normalize(d)), 0.0f);
        E = UnpackLo(res.loHalf) * cosTheta * W;
    }
    float3 irradianceOverPi = min(E / kPi, kHalfMax);
    g_giOut[id.xy] = float4(irradianceOverPi, float(M));
}
