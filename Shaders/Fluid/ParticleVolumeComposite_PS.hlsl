// Temporal path, step 3: draws the resolved premultiplied colour over SceneColor (ONE / INV_SRC_ALPHA blend,
// as ParticleVolume_PS). Vertex stage: Fluid/SmokeVolume_VS.hlsl.

cbuffer ParticleVolumeTemporalCB : register(b1)
{
    row_major float4x4 u_prevViewProj;
    float4             u_size;    // w, h, 1/w, 1/h
    float4             u_params;  // x = blend, y = history valid 0/1
};

StructuredBuffer<uint2> g_resolved : register(t0);

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

float4 PSMain(PSInput input) : SV_Target0
{
    const uint2 size = uint2(u_size.xy);
    const uint2 pixel = min(uint2(input.position.xy), size - 1u);
    const uint2 p = g_resolved[pixel.y * size.x + pixel.x];
    return float4(f16tof32(p.x & 0xffffu), f16tof32(p.x >> 16u), f16tof32(p.y & 0xffffu), f16tof32(p.y >> 16u));
}
