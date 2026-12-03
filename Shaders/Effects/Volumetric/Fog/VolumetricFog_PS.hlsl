// VolumetricFog_PS.hlsl (VF-1a)
//
// Per-pixel ray-marched height fog lit by the directional light through its CSM, composited over
// SceneColor as  final = scene * T + S  (blend ONE / SRC_ALPHA, alpha = T).
//
// Medium: sigma_t(h) = density * exp(-falloff * max(h - baseHeight, 0)) (exponential height fog),
// albedo = sigma_s / sigma_t. Each step integrates the in-scattering analytically over the step,
// Sint = (S - S * exp(-sigma_t * ds)) / sigma_t (Hillaire 2015, "Physically Based and Unified
// Volumetric Rendering in Frostbite", energy-conserving integration). Phase = Henyey-Greenstein.
// The march starts at an interleaved-gradient offset (Jimenez 2014) instead of a froxel grid; the
// froxel volume, temporal reprojection and local lights are later stages (VF-1b / VF-2).
// Shadow: one comparison tap per step in the cascade that SelectShadowCascade would pick, no PCF;
// the VSM directional mode and an untrusted SWRT shadow count as lit.
// Froxel mode (VF-1b, g_fogView.z = 1): VolumetricFogInject_PS has already integrated the volume, so
// this pass takes one trilinear 3D sample at the pixel's slice coordinate instead of marching.
// FG-1b: the water fog sheet is left out of the froxel volume and marched here per pixel over the
// short ray segment that can hold it. A layer 0.4 m thick lying right in front of the water surface
// is far thinner than a slice; spread over its slice and interpolated linearly to the surface
// distance, its share depended on where the surface fell inside the slice, which drew dark arcs at
// constant view distance. UE splits fog the same way (exponential height fog per pixel, volumetric
// fog in froxels).

#include "VolumetricFog_Common.hlsli"

Texture3D<float4> g_froxelVolume : register(t2);
SamplerState      g_froxelSampler : register(s0);

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

// (in-scatter, transmittance) of the froxel volume from the camera to `dist` along the pixel ray.
// Texel k holds the integral up to edge k + 1, so edge index e sits at texel e - 1; before edge 1
// the value fades in from (0, 1) at the camera.
float4 SampleFroxelFog(float2 uv, float dist)
{
    float e = FroxelEdgeIndex(dist);
    float w = (max(e, 1.0f) - 0.5f) / FROXEL_SLICES;
    float4 v = g_froxelVolume.SampleLevel(g_froxelSampler, float3(uv, w), 0.0f);
    if (e < 1.0f) v = lerp(float4(0.0f, 0.0f, 0.0f, 1.0f), v, e);
    return v;
}

static const float SHEET_STEP_M    = 0.2f;   // about two sheet cells (12 m pool / 128)
static const int   SHEET_MAX_STEPS = 16;

float4 PSMain(PSInput input) : SV_TARGET0
{
    int2 pixel = int2(input.position.xy);
    float depth = g_sceneDepth.Load(int3(pixel, 0));
    float2 ndc = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);

    float3 camPos = u_cameraPos.xyz;
    float4 farH = mul(float4(ndc, max(depth, 1e-7f), 1.0f), u_invCameraPV);
    float3 farPt = farH.xyz / farH.w;
    float3 toPt = farPt - camPos;
    float sceneDist = length(toPt);
    float3 dir = toPt / max(sceneDist, 1e-6f);
    // Sky (reverse-Z depth 0) and everything past the range use the max distance.
    float dist = (depth <= 0.0f) ? g_fogShape.y : min(sceneDist, g_fogShape.y);

    float jitter = frac(52.9829189f * frac(dot(input.position.xy, float2(0.06711056f, 0.00583715f))));

    if (g_fogView.z > 0.5f)
    {
        float4 v = SampleFroxelFog(input.uv, dist);
        float t0, t1;
        if (g_fogExtra.z > 0.5f && WaterFogSheetRayInterval(camPos, dir, dist, t0, t1))
        {
            const float len = t1 - t0;
            const int sheetSteps = clamp((int)ceil(len / SHEET_STEP_M), 4, SHEET_MAX_STEPS);
            const float sheetDs = len / float(sheetSteps);
            float3 sheetScatter = 0.0f;
            float sheetT = 1.0f;
            [loop]
            for (int i = 0; i < sheetSteps; ++i)
            {
                float3 p = camPos + dir * (t0 + (float(i) + jitter) * sheetDs);
                float sigmaT = WaterFogSheetExtinction(p);
                if (sigmaT <= 1e-7f) continue;
                float3 S = FogInScatter(p, dir) * (sigmaT * g_fogMedium.w);
                float stepT = exp(-sigmaT * sheetDs);
                sheetScatter += sheetT * (S - S * stepT) / sigmaT;
                sheetT *= stepT;
            }
            // The sheet is composited as if it sat at the segment entry: fog in front of t0, then the
            // sheet, then the rest of the froxel fog behind it (dimmed by the sheet).
            float4 atEntry = SampleFroxelFog(input.uv, t0);
            v.rgb = atEntry.rgb + atEntry.a * sheetScatter + sheetT * (v.rgb - atEntry.rgb);
            v.a *= sheetT;
        }
        return v;
    }

    int steps = max((int)g_fogShape.z, 1);
    float ds = dist / float(steps);

    float3 scatter = 0.0f;
    float transmittance = 1.0f;
    for (int s = 0; s < steps; ++s)
    {
        FogIntegrateStep(camPos + dir * ((float(s) + jitter) * ds), dir, ds, scatter, transmittance);
        if (transmittance < 1e-3f) break;
    }
    return float4(scatter, transmittance);
}
