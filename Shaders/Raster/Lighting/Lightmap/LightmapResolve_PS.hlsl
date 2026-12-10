// Lightmap L2 screen resolve: writes the baked sun texels (Lightmap::LightmapSunBake::texels) of the
// surface visible at each pixel into "LightmapScreen" (R = sun visibility, G = N.L x visibility,
// A = 1 where a lightmapped surface was found). DeferredLighting_PS reads it at t28.
//
// No depth buffer is bound: a fragment is kept only when its camera distance matches the one the
// GBuffer stored for that pixel (GBufferNormal.w), so hidden lightmap surfaces and pixels drawn by
// meshes without a lightmap leave A = 0. The page is sampled bilinearly by hand, skipping empty
// texels (A = 0) so chart borders do not fade toward black.

cbuffer CameraCB : register(b0)
{
    row_major float4x4 u_viewProj;
    row_major float4x4 u_unused;
    float4 u_cameraPos;
    float4 u_pageSize;
};

StructuredBuffer<uint> LightmapTexels : register(t0); // RGBA8 per texel, R in the low byte
Texture2D<float4> GBufferNormal : register(t1);

struct PSIn
{
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
    float2 uv2      : TEXCOORD1;
};

float4 UnpackTexel(int2 texel, int2 pageSize)
{
    texel = clamp(texel, int2(0, 0), pageSize - 1);
    const uint v = LightmapTexels[texel.y * pageSize.x + texel.x];
    return float4(v & 0xFF, (v >> 8) & 0xFF, (v >> 16) & 0xFF, v >> 24) / 255.0;
}

float4 PSMain(PSIn input, bool isFrontFace : SV_IsFrontFace) : SV_Target
{
    // The texels hold the front side's N.L x visibility; back faces of two-sided meshes keep the
    // runtime sun (A = 0) instead of borrowing it.
    if (!isFrontFace)
        discard;
    const float gbufferDistance = GBufferNormal.Load(int3(int2(input.position.xy), 0)).w;
    const float pixelDistance = length(input.worldPos - u_cameraPos.xyz);
    if (gbufferDistance <= 0.0 || abs(pixelDistance - gbufferDistance) > 0.01 + 0.01 * pixelDistance)
        discard;

    const int2 pageSize = int2(u_pageSize.xy);
    const float2 t = input.uv2 * u_pageSize.xy - 0.5;
    const int2 base = int2(floor(t));
    const float2 f = t - floor(t);
    float4 sum = 0.0;
    float weightSum = 0.0;
    [unroll] for (int i = 0; i < 4; ++i) {
        const int2 offset = int2(i & 1, i >> 1);
        const float4 c = UnpackTexel(base + offset, pageSize);
        const float2 w2 = lerp(1.0 - f, f, float2(offset));
        const float w = w2.x * w2.y * (c.a > 0.5 ? 1.0 : 0.0);
        sum += c * w;
        weightSum += w;
    }
    if (weightSum <= 0.0)
        discard;
    return float4(sum.rg / weightSum, 0.0, 1.0);
}
