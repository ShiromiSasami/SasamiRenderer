// NativeSky_PS.hlsl -- the renderer's own analytic sky, drawn as the background of the native path.
//
// The native backends used to clear to a flat grey and draw nothing else behind the geometry, so
// every scene sat against a uniform slab of colour. This draws the same sky the D3D12 path gets.
//
// The ray reconstruction, the environment-cube / ComputeSkyColor choice and the tonemap live in
// NativeSkyShade.hlsli, shared with Vulkan's Backend/Native/NativeSky.hlsl; only the cbuffer is DX11's.
// Relative to this file, not to the shader root: D3D_COMPILE_STANDARD_FILE_INCLUDE resolves an
// include against the directory of the file doing the including, so a root-relative path fails
// to open (it did, silently, until the log was read).
#include "../NativeSkyShade.hlsli"

cbuffer NativeSkyCB : register(b0)
{
    row_major float4x4 u_invViewProjection;
    float4             u_cameraPos;      // xyz = camera world position
    float4             u_sunDirection;   // xyz = light-to-surface direction, w = intensity
    float4             u_sunColor;       // rgb = sun colour, w = 1 when an HDR environment cube is bound
    float4             u_exposureParams; // x = exposure (RenderSettings::exposure)
};

// The HDR environment cube built by Skybox::BuildNativeCubemap from the loaded panorama. It only
// exists after that asynchronous load finishes, so u_sunColor.w gates it and ComputeSkyColor()
// stays the fallback -- otherwise the first frames of every run would sample an unbound texture.
TextureCube  EnvCube    : register(t0);
SamplerState EnvSampler : register(s0);

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

float4 PSMain(PSInput input) : SV_TARGET
{
    return NativeShadeSky(input.uv, u_invViewProjection, EnvCube, EnvSampler, u_sunColor.w > 0.5f,
                          u_sunDirection.xyz, u_sunDirection.w, u_sunColor.rgb, u_exposureParams.x);
}
