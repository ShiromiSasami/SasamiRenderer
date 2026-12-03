// AerialPerspective_PS.hlsl (AP-1)
//
// Applies the atmosphere's aerial perspective volume (AtmosphereAerialPerspective_CS) to the lit scene:
//   final = scene * T + S   (blend ONE / SRC_ALPHA, alpha = T; same PSO setup as VolumetricFog_PS)
// One trilinear sample per pixel at (screen uv, slice coordinate of the pixel's distance). The volume stores
// slice k at maxKm * ((k + 1) / N)^2, so w = sqrt(d / maxKm) and texel k sits at w = (k + 1) / N. Before the
// first slice the result fades in linearly from (0, 1) (UE does the same). Sky pixels (reverse-Z depth 0)
// keep the sky, which already contains the atmosphere. Hillaire 2020 section 5.4.
// Shares the VolumetricFog root signature: b0 root constants, t0 scene depth (table 1), t2 the volume (table 4),
// s0 trilinear clamp.

cbuffer AerialCB : register(b0)
{
    row_major float4x4 g_invPV;   // [0..15]  inverse view-projection of this frame
    float4 g_camera;              // [16..19] xyz camera position (world units), w km per world unit
    float4 g_volume;              // [20..23] x maxKm, y startKm, z slice count, w unused
};

Texture2D<float>  g_sceneDepth   : register(t0);
Texture3D<float4> g_aerialVolume : register(t2);
SamplerState      g_volumeSampler : register(s0);

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

float4 PSMain(PSInput input) : SV_TARGET0
{
    const float depth = g_sceneDepth.Load(int3(int2(input.position.xy), 0));
    if (depth <= 0.0f) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    const float2 ndc = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    const float4 h = mul(float4(ndc, depth, 1.0f), g_invPV);
    const float3 world = h.xyz / h.w;
    const float distanceKm = length(world - g_camera.xyz) * g_camera.w - g_volume.y;
    if (distanceKm <= 0.0f) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }

    const float slices = g_volume.z;
    const float w = sqrt(saturate(distanceKm / max(g_volume.x, 1e-6f)));
    const float fade = saturate(w * slices);   // 0 at the camera, 1 at the end of the first slice
    const float z = max(w - 0.5f / slices, 0.5f / slices);
    const float4 ap = g_aerialVolume.SampleLevel(g_volumeSampler, float3(input.uv, z), 0.0f);
    return float4(ap.rgb * fade, lerp(1.0f, ap.a, fade));
}
