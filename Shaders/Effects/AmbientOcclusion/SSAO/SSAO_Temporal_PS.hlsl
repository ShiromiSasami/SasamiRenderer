// SSAO temporal accumulation (SsaoStabilitySettings::temporal).
// Reprojects last frame's accumulated AO through the camera motion only (static scene, no motion vectors):
// world position from this frame's depth -> previous view-projection -> history UV, bilinear over the four
// history texels that still describe the same surface (their stored distance to the previous camera matches
// within temporalDepthTolerance), optional clamp of the history to the min/max of this frame's raw AO in a
// 3x3 neighbourhood (Karis 2014 "High Quality Temporal Supersampling" neighbourhood clamp), then an
// exponential blend with weight alpha for the current frame. The noise rotation changes every frame while this
// runs, so the history converges to the average over rotations. Output: r = AO, g = distance to camera
// (read back next frame for the rejection test).
cbuffer TemporalCB : register(b0)
{
    row_major float4x4 u_prevCameraPV;
    row_major float4x4 u_cameraInvPV;
    float4 u_temporalParams;  // x alpha (current weight), y relative distance tolerance, z history valid 0/1, w clamp 0/1
    float4 u_screenSize;      // x width, y height, z 1/width, w 1/height
    float4 u_cameraPos;       // xyz current camera position
    float4 u_prevCameraPos;   // xyz previous camera position
}

Texture2D<float4> t_current : register(t0);   // raw SSAO of this frame (r)
Texture2D<float>  t_depth   : register(t1);
Texture2D<float4> t_history : register(t2);   // previous output: r AO, g distance to the previous camera
SamplerState      s_point   : register(s0);

#include "Shared/Common/WorldPosReconstruction.hlsli"

struct PSInput
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float4 PSMain(PSInput input) : SV_Target
{
    const int2 pixel = int2(input.pos.xy);
    const float depth = t_depth.Load(int3(pixel, 0)).r;
    if (depth <= 0.0f)
    {
        return float4(1.0f, 0.0f, 0.0f, 1.0f);
    }

    const float3 worldPos = ReconstructWorldPos(input.uv, depth);
    const float distance = length(worldPos - u_cameraPos.xyz);
    const float current = t_current.Load(int3(pixel, 0)).r;
    if (u_temporalParams.z < 0.5f)
    {
        return float4(current, distance, 0.0f, 1.0f);
    }

    const float4 prevClip = mul(float4(worldPos, 1.0f), u_prevCameraPV);
    if (prevClip.w <= 1e-5f)
    {
        return float4(current, distance, 0.0f, 1.0f);
    }
    const float2 prevUv = prevClip.xy / prevClip.w * float2(0.5f, -0.5f) + 0.5f;
    if (any(prevUv < 0.0f) || any(prevUv > 1.0f))
    {
        return float4(current, distance, 0.0f, 1.0f);
    }

    // Bilinear over valid taps only.
    const float expected = length(worldPos - u_prevCameraPos.xyz);
    const float tolerance = max(u_temporalParams.y * expected, 1e-4f);
    const float2 texel = prevUv * u_screenSize.xy - 0.5f;
    const int2 base = int2(floor(texel));
    const float2 f = texel - float2(base);
    const int2 maxPixel = int2(u_screenSize.xy) - 1;
    float history = 0.0f;
    float weightSum = 0.0f;
    [unroll]
    for (int i = 0; i < 4; ++i)
    {
        const int2 offset = int2(i & 1, i >> 1);
        const int2 p = clamp(base + offset, int2(0, 0), maxPixel);
        const float2 tap = t_history.Load(int3(p, 0)).rg;
        const float bilinear = (offset.x ? f.x : 1.0f - f.x) * (offset.y ? f.y : 1.0f - f.y);
        const float w = (abs(tap.g - expected) < tolerance) ? bilinear : 0.0f;
        history += tap.r * w;
        weightSum += w;
    }
    if (weightSum < 1e-3f)
    {
        return float4(current, distance, 0.0f, 1.0f);
    }
    history /= weightSum;

    if (u_temporalParams.w > 0.5f)
    {
        float lo = current;
        float hi = current;
        [unroll]
        for (int y = -1; y <= 1; ++y)
        {
            [unroll]
            for (int x = -1; x <= 1; ++x)
            {
                const int2 p = clamp(pixel + int2(x, y), int2(0, 0), maxPixel);
                const float v = t_current.Load(int3(p, 0)).r;
                lo = min(lo, v);
                hi = max(hi, v);
            }
        }
        history = clamp(history, lo, hi);
    }

    // A partly rejected footprint trusts the history less.
    const float alpha = lerp(1.0f, saturate(u_temporalParams.x), saturate(weightSum));
    return float4(lerp(history, current, alpha), distance, 0.0f, 1.0f);
}
