#include "SSAO_NormalDecode.hlsli"

cbuffer BlurCB : register(b0)
{
    row_major float4x4 u_cameraPV;
    row_major float4x4 u_cameraInvPV;
    float4 u_ssaoParams;
    float4 u_screenSize;
    float4 u_cameraPos;
    float4 u_ssaoStability;   // y: blur mode (SsaoBlurMode) 0 NDC 5x5 (old), 1 linear 5x5, 2 linear 4x4 box
    float4 u_ssaoStability2;  // x: relative linear-depth tolerance
}

Texture2D<float4> t_ssao   : register(t0);
Texture2D<float>  t_depth  : register(t1);
Texture2D<float4> t_normal : register(t2);
SamplerState      s_point  : register(s0);

struct PSInput
{
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

float3 DecodeNormal(float2 uv)
{
    float3 encoded = t_normal.SampleLevel(s_point, uv, 0).xyz;
    return DecodeNormalFromEncoded(encoded);
}

// Linear view depth of a reverse-Z device depth: unprojecting (0, 0, z, 1) gives w = 1 / viewDepth
// (same as LinearViewDepthFromNdcZ in PBR_Shadow.hlsli).
float LinearViewDepth(float deviceDepth)
{
    const float invW = mul(float4(0.0f, 0.0f, deviceDepth, 1.0f), u_cameraInvPV).w;
    return 1.0f / max(invW, 1e-8f);
}

float4 PSMain(PSInput input) : SV_Target
{
    const float2 uv = input.uv;
    const float2 texelSize = u_screenSize.zw;
    const float centerDepth = t_depth.SampleLevel(s_point, uv, 0).r;

    // Reverse-Z: far plane is depth == 0.0, so background/empty pixels satisfy depth <= 0.0.
    if (centerDepth <= 0.0f)
    {
        return float4(1.0f, 1.0f, 1.0f, 1.0f);
    }

    const float3 centerNormal = DecodeNormal(uv);
    const uint blurMode = (uint)(u_ssaoStability.y + 0.5f);
    static const float kernel[5] = { 0.0625f, 0.25f, 0.375f, 0.25f, 0.0625f };

    // NDC depth differences shrink with distance (~near / z^2), so the old weight lets far taps through across
    // silhouettes. The linear modes compare view depths relative to the centre instead.
    const float centerLinear = (blurMode != 0u) ? LinearViewDepth(centerDepth) : 0.0f;
    const float invTolerance = 1.0f / max(u_ssaoStability2.x * centerLinear, 1e-5f);

    // Box: offsets -2..1 cover one period of the 4x4 noise tile wherever the window sits.
    const int lo = -2;
    const int hi = (blurMode == 2u) ? 1 : 2;

    float result = 0.0f;
    float weightSum = 0.0f;

    [loop]
    for (int y = lo; y <= hi; ++y)
    {
        [loop]
        for (int x = lo; x <= hi; ++x)
        {
            const float2 sampleUv = uv + float2((float)x, (float)y) * texelSize;
            const float sampleDepth = t_depth.SampleLevel(s_point, sampleUv, 0).r;
            const float sampleAo = t_ssao.SampleLevel(s_point, sampleUv, 0).r;
            const float3 sampleNormal = DecodeNormal(sampleUv);

            float depthWeight;
            if (blurMode == 0u)
            {
                const float depthDiff = abs(centerDepth - sampleDepth);
                depthWeight = exp(-depthDiff * 32.0f);
            }
            else
            {
                depthWeight = (sampleDepth > 0.0f)
                    ? exp(-abs(LinearViewDepth(sampleDepth) - centerLinear) * invTolerance)
                    : 0.0f;
            }

            const float normalDiff = 1.0f - saturate(dot(centerNormal, sampleNormal));
            const float normalWeight = exp(-normalDiff * 24.0f);

            const float spatial = (blurMode == 2u) ? 1.0f : kernel[x + 2] * kernel[y + 2];
            const float w = spatial * depthWeight * normalWeight;
            result += sampleAo * w;
            weightSum += w;
        }
    }

    const float blurred = result / max(weightSum, 1e-4f);
    return float4(blurred, blurred, blurred, 1.0f);
}
