// TemporalAA_CS.hlsl -- the renderer's own temporal anti-aliasing (render.upscaler taa, TaaTemporalUpscaler.cpp).
//
// Follows Karis 2014 "High Quality Temporal Supersampling" (SIGGRAPH Advances): the current frame is
// reconstructed at the unjittered output pixel from the 3x3 jittered neighbourhood, the history is read with
// the motion vector of the nearest (closest depth) neighbour through a Catmull-Rom filter, clipped to the
// neighbourhood in YCoCg, and blended with luminance weights 1 / (1 + luma) against flicker. The clip box is the
// variance box of Salvi 2016 "An Excursion in Temporal Supersampling" (mean +- gamma * sigma), intersected with
// the min / max box. Designed for render scale 1; at a lower scale it still runs (render pixels are mapped onto
// the output) but is a plain TAAU without the extra care FSR takes.
//
// Inputs follow Docs/Notes/temporal-upscaling-prereqs.md: SceneColor is linear HDR, depth is reverse-Z,
// motion = previous UV - current unjittered UV, and a world point at unjittered UV u is drawn at u + jitterUv.
//
// t0 SceneColor (render size)   t1 SceneDepth (render size)   t2 motion vectors (render size, RG)
// t3 history (output size)      u0 output (output size)       u1 history write (output size)

cbuffer TaaCB : register(b0)
{
    float2 g_renderSize;
    float2 g_outputSize;
    float2 g_jitterUv;      // this frame's jitter in UV (jitter pixels / render size)
    float  g_reset;         // 1: the history is not a previous frame of this view
    float  g_currentWeight; // share of the current frame in the blend (Karis: about 0.04..0.1)
};

Texture2D<float4>   g_color      : register(t0);
Texture2D<float>    g_depth      : register(t1);
Texture2D<float4>   g_motion     : register(t2);
Texture2D<float4>   g_history    : register(t3);
RWTexture2D<float4> g_output     : register(u0);
RWTexture2D<float4> g_historyOut : register(u1);
SamplerState        g_linearClamp : register(s0);

// Variance clip width (Salvi 2016 uses about 1; a little wider keeps more of the history on thin features).
static const float CLIP_GAMMA = 1.25f;

float3 RgbToYCoCg(float3 c)
{
    return float3(dot(c, float3(0.25f, 0.5f, 0.25f)),
                  dot(c, float3(0.5f, 0.0f, -0.5f)),
                  dot(c, float3(-0.25f, 0.5f, -0.25f)));
}

float3 YCoCgToRgb(float3 c)
{
    return float3(c.x + c.y - c.z, c.x + c.z, c.x - c.y - c.z);
}

float3 LoadColor(int2 pixel)
{
    const int2 clamped = clamp(pixel, int2(0, 0), int2(g_renderSize) - 1);
    const float3 c = g_color.Load(int3(clamped, 0)).rgb;
    // A NaN / Inf from upstream would otherwise stay in the history forever.
    return all(isfinite(c)) ? max(c, 0.0f) : float3(0.0f, 0.0f, 0.0f);
}

// 5-tap Catmull-Rom through bilinear taps (the corner taps dropped), as in Jimenez's filmic SMAA T2x and UE.
float3 SampleHistoryCatmullRom(float2 uv)
{
    const float2 samplePos = uv * g_outputSize;
    const float2 texPos1 = floor(samplePos - 0.5f) + 0.5f;
    const float2 f = samplePos - texPos1;
    const float2 w0 = f * (-0.5f + f * (1.0f - 0.5f * f));
    const float2 w1 = 1.0f + f * f * (-2.5f + 1.5f * f);
    const float2 w2 = f * (0.5f + f * (2.0f - 1.5f * f));
    const float2 w3 = f * f * (-0.5f + 0.5f * f);
    const float2 w12 = w1 + w2;
    const float2 offset12 = w2 / w12;
    const float2 invSize = 1.0f / g_outputSize;
    const float2 uv0 = (texPos1 - 1.0f) * invSize;
    const float2 uv3 = (texPos1 + 2.0f) * invSize;
    const float2 uv12 = (texPos1 + offset12) * invSize;

    float3 result = 0.0f;
    result += g_history.SampleLevel(g_linearClamp, float2(uv12.x, uv0.y), 0.0f).rgb * (w12.x * w0.y);
    result += g_history.SampleLevel(g_linearClamp, float2(uv0.x, uv12.y), 0.0f).rgb * (w0.x * w12.y);
    result += g_history.SampleLevel(g_linearClamp, float2(uv12.x, uv12.y), 0.0f).rgb * (w12.x * w12.y);
    result += g_history.SampleLevel(g_linearClamp, float2(uv3.x, uv12.y), 0.0f).rgb * (w3.x * w12.y);
    result += g_history.SampleLevel(g_linearClamp, float2(uv12.x, uv3.y), 0.0f).rgb * (w12.x * w3.y);
    const float weight = w12.x * w0.y + w0.x * w12.y + w12.x * w12.y + w3.x * w12.y + w12.x * w3.y;
    // Catmull-Rom overshoots (negative lobes); the clip below bounds it, this keeps it non-negative.
    return max(result / max(weight, 1e-5f), 0.0f);
}

// Karis 2014: move the history towards the box centre until it is inside the box (not a per-channel clamp,
// which shifts the hue).
float3 ClipToBox(float3 history, float3 boxMin, float3 boxMax)
{
    const float3 center = 0.5f * (boxMax + boxMin);
    const float3 extent = max(0.5f * (boxMax - boxMin), 1e-5f);
    const float3 offset = history - center;
    const float3 units = abs(offset / extent);
    const float maxUnit = max(units.x, max(units.y, units.z));
    return maxUnit > 1.0f ? center + offset / maxUnit : history;
}

[numthreads(8, 8, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= uint2(g_outputSize))) {
        return;
    }
    const float2 uv = (float2(id.xy) + 0.5f) / g_outputSize;
    // Render pixel whose jittered centre is nearest to this output pixel's unjittered centre.
    const float2 renderPos = (uv + g_jitterUv) * g_renderSize;
    const int2 centerPixel = int2(floor(renderPos));

    float3 m1 = 0.0f;
    float3 m2 = 0.0f;
    float3 boxMin = 1e30f;
    float3 boxMax = -1e30f;
    float3 current = 0.0f;
    float currentWeight = 0.0f;
    float closestDepth = -1.0f;
    int2 closestPixel = centerPixel;
    [unroll]
    for (int y = -1; y <= 1; ++y) {
        [unroll]
        for (int x = -1; x <= 1; ++x) {
            const int2 pixel = centerPixel + int2(x, y);
            const float3 rgb = LoadColor(pixel);
            const float3 c = RgbToYCoCg(rgb);
            m1 += c;
            m2 += c * c;
            boxMin = min(boxMin, c);
            boxMax = max(boxMax, c);
            // Reconstruction filter at the unjittered pixel centre: Gaussian fit of Blackman-Harris (Karis 2014),
            // distance in render pixels.
            const float2 d = (float2(pixel) + 0.5f) - renderPos;
            const float w = exp(-2.29f * dot(d, d));
            current += rgb * w;
            currentWeight += w;
            // Reverse-Z: the closest surface has the largest depth.
            const int2 clamped = clamp(pixel, int2(0, 0), int2(g_renderSize) - 1);
            const float depth = g_depth.Load(int3(clamped, 0));
            if (depth > closestDepth) {
                closestDepth = depth;
                closestPixel = clamped;
            }
        }
    }
    current /= max(currentWeight, 1e-5f);

    float3 result = current;
    const float2 motion = g_motion.Load(int3(closestPixel, 0)).xy;
    const float2 historyUv = uv + motion;
    const bool historyInside = all(historyUv >= 0.0f) && all(historyUv <= 1.0f);
    if (g_reset < 0.5f && historyInside && all(isfinite(motion))) {
        const float3 mean = m1 / 9.0f;
        const float3 sigma = sqrt(max(m2 / 9.0f - mean * mean, 0.0f));
        const float3 clipMin = max(boxMin, mean - CLIP_GAMMA * sigma);
        const float3 clipMax = min(boxMax, mean + CLIP_GAMMA * sigma);
        const float3 historyYCoCg = ClipToBox(RgbToYCoCg(SampleHistoryCatmullRom(historyUv)), clipMin, clipMax);
        const float3 history = max(YCoCgToRgb(historyYCoCg), 0.0f);

        const float currentLuma = RgbToYCoCg(current).x;
        const float historyLuma = historyYCoCg.x;
        const float wc = g_currentWeight / (1.0f + currentLuma);
        const float wh = (1.0f - g_currentWeight) / (1.0f + historyLuma);
        const float3 blended = (current * wc + history * wh) / max(wc + wh, 1e-5f);
        result = all(isfinite(blended)) ? blended : current;
    }

    g_output[id.xy] = float4(result, 1.0f);
    g_historyOut[id.xy] = float4(result, 1.0f);
}
