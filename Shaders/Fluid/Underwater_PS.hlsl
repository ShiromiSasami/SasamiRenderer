// Underwater_PS.hlsl
// Stage 4g-1 (CinemaApp): what the water between the camera and every visible point does to it while the camera
// is under the ocean surface. Full-screen, after the ocean and the foam sprites, reading a snapshot of SceneColor
// (t0, UnderwaterBackdropCopy) and SceneDepth (t1). Whether the camera is under the water is decided on the CPU
// from the same OceanSurfaceHeightField the caustics read; the pass is skipped above the water.
// Homogeneous single-scattering medium (Premoze & Ashikhmin 2001, constant-medium solution):
//   L = L0 T + Ls (1 - T),  T = exp(-sigma d),  sigma = sigma_a + sigma_s,
// d = camera-to-surface distance, capped at maxDistance for the sky and far pixels. sigma_a is the water's
// absorption (OceanSurfaceShading::absorption, red goes first), sigma_s a grey scattering term (by eye).
// Ls = the deep-water scatter colour (OceanSurfaceShading::scatterColor) lit by sun + sky, dimmed by
// exp(-sigma_a * depth below the surface), the same in-scatter OceanSurface_PS uses from above, so the two
// agree across the surface. Not modelled: the surface from below (Snell's window, 4g-2), light shafts,
// a camera half in and half out (4g-3).

cbuffer UnderwaterCB : register(b0)
{
    row_major float4x4 invViewProj;
    row_major float4x4 params;   // [0] = absorption rgb (1/m), scattering (1/m)
                                 // [1] = scatter colour rgb, max distance (m)
                                 // [2] = camera depth below the surface (m), skybox bound, viewport w, h
                                 // [3] = unused
    float4 extra0;   // xyz camera position, w unused
    float4 extra1;   // xyz sun direction (light to surface), w sun intensity
    float4 extra2;   // rgb sun colour, w unused
};

Texture2D SceneColorTex : register(t0);
Texture2D<float> SceneDepthTex : register(t1);
TextureCube SkyTex : register(t2);
SamplerState SkySampler : register(s0);

struct PSInput
{
    float4 pos : SV_POSITION;
};

float4 PSMain(PSInput input) : SV_Target0
{
    const int2 pixel = int2(input.pos.xy);
    const float3 scene = SceneColorTex.Load(int3(pixel, 0)).rgb;
    const float depth = SceneDepthTex.Load(int3(pixel, 0));
    const float2 uv = (float2(pixel) + 0.5f) / max(params[2].zw, 1.0f.xx);
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float maxDistance = params[1].w;
    float distance = maxDistance;
    // Reverse-Z: depth 0 is the far plane (sky).
    if (depth > 0.0f) {
        const float4 h = mul(float4(ndc, depth, 1.0f), invViewProj);
        distance = min(length(h.xyz / h.w - extra0.xyz), maxDistance);
    }

    const float3 sigmaA = params[0].rgb;
    const float3 sigma = sigmaA + params[0].w;
    const float3 transmittance = exp(-sigma * distance);
    // Light reaching the water around the camera: sun + sky, dimmed by the water above the camera.
    const float3 sun = extra2.rgb * extra1.w * saturate(-extra1.y);
    // One zenith sample of the skybox stands in for the sky hemisphere (as in OceanSurface_PS).
    const float3 sky = params[2].y > 0.5f ? SkyTex.SampleLevel(SkySampler, float3(0.0f, 1.0f, 0.0f), 0).rgb : sun * 0.2f;
    const float3 ambient = (sun * 0.5f + sky * 0.5f) * exp(-sigmaA * params[2].x);
    const float3 inScatter = params[1].rgb * ambient;
    return float4(scene * transmittance + inScatter * (1.0f - transmittance), 1.0f);
}
