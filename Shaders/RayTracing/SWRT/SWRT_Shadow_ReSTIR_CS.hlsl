//
// SWRT_Shadow_ReSTIR_CS.hlsl
// ReSTIR DI light selection + traced visibility for the raster deferred lighting
// (SwrtReSTIRLightingRenderPass, read by DeferredLighting_PS at t23).
//
// For each pixel: reads the raster GBufferNormal (encoded normal + linear camera
// distance, the same input as SWRT_AO_CS), resamples M=4 uniformly drawn candidate
// lights with Weighted Reservoir Sampling (Bitterli et al. 2020, RIS), casts one shadow
// ray to the selected light and stores the reservoir, not radiance:
//   x = selected light index + 1 (0 = none; points first, then spots)
//   y = W * visibility (unbiased contribution weight, 0 when the ray is blocked)
// DeferredLighting_PS evaluates its own BRDF for that light and scales it by y, which
// replaces its point/spot loops for the lights uploaded here (no double counting).
//
// Bindings:
//   b0  : ReSTIRFrameConstants
//   t0-t5 : BVH SRVs (for shadow rays)
//   t6  : g_gbuffer   (raster GBufferNormal)
//   t12 : g_pointLights (inline SRV)
//   t13 : g_spotLights  (inline SRV)
//   u0  : g_shadowOut   (R16G16B16A16_FLOAT)
//

#include "RayTracing/SWRT/SWRT_Common.hlsli"
#include "RayTracing/SWRT/SWRT_Reservoir.hlsli"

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
    uint   g_cbPad0;
    uint   g_cbPad1;
    uint   g_punctualLightFalloff; // RendererEnums::PunctualLightFalloff (offset 256)
};

Texture2D<float4> g_gbuffer : register(t6);  // raster GBufferNormal

#include "RayTracing/SWRT/SWRT_LightTypes.hlsli"
StructuredBuffer<GpuPointLightRT> g_pointLights : register(t12);
StructuredBuffer<GpuSpotLightRT>  g_spotLights  : register(t13);

RWTexture2D<float4> g_shadowOut : register(u0);

// ---- Candidate count ----
static const uint kM = 4u;

// ---- Reconstruct world position from GBuffer ----
float3 ReconstructWorldPos(uint2 pixel, float linearDepth)
{
    float ndcX =  ((float(pixel.x) + 0.5f) / float(g_renderWidth))  * 2.0f - 1.0f;
    float ndcY = -((float(pixel.y) + 0.5f) / float(g_renderHeight)) * 2.0f + 1.0f;
    // Reverse-Z: far plane is NDC z = 0 (see SWRT_Reflection_Shading.hlsli).
    float4 viewRayH = mul(float4(ndcX, ndcY, 0.0f, 1.0f), g_invVP);
    float3 viewRay  = normalize(viewRayH.xyz / viewRayH.w - g_cameraPos);
    return g_cameraPos + viewRay * linearDepth;
}

// ---- Evaluate p_hat for a candidate light ----
float EvalPhatShadow(uint i, float3 pos, float3 N)
{
    if (i == 0xFFFFFFFFu) return 0.0f;
    uint totalLights = g_pointLightCount + g_spotLightCount;
    if (i >= totalLights) return 0.0f;
    if (i < g_pointLightCount)
    {
        GpuPointLightRT pl = g_pointLights[i];
        return PhatPoint(pos, N, pl.pos, pl.colorIntensity, pl.range, g_punctualLightFalloff);
    }
    uint si = i - g_pointLightCount;
    GpuSpotLightRT sl = g_spotLights[si];
    float3 toLight = sl.pos - pos;
    float  dist    = length(toLight);
    if (dist >= sl.range) return 0.0f;
    float3 L = toLight / dist;
    float  cosA = dot(-L, normalize(sl.dir));
    if (cosA < sl.cosOuter) return 0.0f;
    float spotA = smoothstep(sl.cosOuter, sl.cosInner, cosA);
    return PhatPoint(pos, N, sl.pos, sl.colorIntensity * spotA, sl.range, g_punctualLightFalloff);
}

[numthreads(16, 16, 1)]
void CS_Shadow_ReSTIR(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_renderWidth || id.y >= g_renderHeight) return;

    // Same encoding as SWRT_AO_CS: xyz = normal * 0.5 + 0.5, w = linear camera distance (<= 0 is sky).
    float4 gbuf  = g_gbuffer[id.xy];
    float  depth = gbuf.w;

    uint totalLights = g_pointLightCount + g_spotLightCount;
    if (depth <= 0.0f || totalLights == 0u)
    {
        g_shadowOut[id.xy] = float4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    }

    float3 N        = normalize(gbuf.xyz * 2.0f - 1.0f);
    float3 worldPos = ReconstructWorldPos(id.xy, depth);

    // ---- RIS: M=4 candidates drawn uniformly from all lights (pdf = 1/total) ----
    // The old stratified pick ((k*stride + rand*stride) % total) never reached the lights past
    // M*floor(total/M), e.g. lights 4 and 5 of 6, so they were silently dropped.
    Reservoir r = InitReservoir();
    uint rngState = ReSTIRSeed(id.xy, g_frameIndex, 7u);
    const float invPdf = float(totalLights);
    for (uint k = 0u; k < kM; ++k)
    {
        uint li    = min((uint)(Rand01(rngState) * float(totalLights)), totalLights - 1u);
        float phat = EvalPhatShadow(li, worldPos, N);
        UpdateReservoir(r, li, phat * invPdf, Rand01(rngState));
    }
    FinalizeReservoir(r, EvalPhatShadow(r.lightIndex, worldPos, N));

    // ---- Shadow ray for the selected light ----
    float weight = 0.0f;
    if (r.lightIndex != 0xFFFFFFFFu && r.W > 0.0f)
    {
        uint   li       = r.lightIndex;
        float3 lightPos = (li < g_pointLightCount)
            ? g_pointLights[li].pos
            : g_spotLights[li - g_pointLightCount].pos;
        float3 toLight = lightPos - worldPos;
        float  dist    = length(toLight);
        if (dist > 1e-4f)
        {
            float3 L = toLight / dist;
            bool inShadow = TraceAnyHit(OffsetRay(worldPos, N), L, 0.0f, dist - 0.001f);
            // fp16 storage: keep W finite so the lighting pass never multiplies by inf.
            weight = inShadow ? 0.0f : min(r.W, 65000.0f);
        }
    }

    g_shadowOut[id.xy] = float4(weight > 0.0f ? float(r.lightIndex + 1u) : 0.0f, weight, 0.0f, 1.0f);
}
