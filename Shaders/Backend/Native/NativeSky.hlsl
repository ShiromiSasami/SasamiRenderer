// NativeSky.hlsl -- the renderer's analytic sky for the Vulkan native path.
//
// Same job as Shaders/Native/Dx11/NativeSky_PS.hlsl: both call NativeShadeSky (the ray
// reconstruction, the environment-cube / ComputeSkyColor choice and the tonemap), so the two
// backends cannot disagree about what the sky looks like. Only the constants are Vulkan's own.
#include "../../Native/NativeSkyShade.hlsli"

// Push constants rather than a uniform buffer: the whole payload is 116 bytes, inside the 128 that
// Vulkan guarantees, so this needs no descriptor set of its own, no allocation and no per-frame
// update logic. (The environment cubemap below does need its own descriptor set, but that set holds
// no per-frame data -- it is only rebound when the bound texture changes.)
struct SkyPushConstants
{
    row_major float4x4 invViewProjection;
    float4             cameraPos;     // xyz
    float4             sunDirection;  // xyz = light-to-surface, w = intensity
    float4             sunColor;      // rgb, w = tonemap exposure (RenderSettings::exposure)
    float              hasEnvironmentCube; // 1 = sample g_envCube, 0 = fall back to ComputeSkyColor()
};
[[vk::push_constant]] SkyPushConstants g_sky;

// HDR environment cubemap for the sky. Bound to a 1x1 dummy cube (see
// VulkanGraphicsDeviceSky.cpp's EnsureNativeSkyResources) when no HDR environment is loaded, so this
// declaration is always satisfied -- g_sky.hasEnvironmentCube is what actually decides whether it
// is sampled, keeping ComputeSkyColor() as the fallback for samples with no HDR sky set.
TextureCube  g_envCube    : register(t0);
SamplerState g_envSampler : register(s0);

struct VSOutput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

VSOutput VSMain(uint vertexId : SV_VertexID)
{
    VSOutput o;
    o.uv = float2((vertexId << 1) & 2, vertexId & 2);
    o.position = float4(o.uv * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f), 0.0f, 1.0f);
    return o;
}

float4 PSMain(VSOutput input) : SV_TARGET
{
    return NativeShadeSky(input.uv, g_sky.invViewProjection, g_envCube, g_envSampler, g_sky.hasEnvironmentCube > 0.5f,
                          g_sky.sunDirection.xyz, g_sky.sunDirection.w, g_sky.sunColor.rgb, g_sky.sunColor.w);
}
