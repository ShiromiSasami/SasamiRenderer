#pragma once
// NativeSkyShade.hlsli -- the sky colour of the native path, shared by the DirectX 11 PS
// (Native/Dx11/NativeSky_PS.hlsl) and the Vulkan shader (Backend/Native/NativeSky.hlsl). Each of those
// keeps its own way of receiving the constants (cbuffer vs push constants) and passes them in here.
//
// ComputeSkyColor is included rather than reimplemented: ProceduralSky_PS, the SWRT miss path and the
// water's environment reflection all evaluate this one function, so a scene cannot end up with two
// different skies depending on which surface you look at.
// Relative to this file, not to the shader root: D3D_COMPILE_STANDARD_FILE_INCLUDE resolves an include
// against the directory of the file doing the including, so a root-relative path fails to open on DX11.
#include "../Effects/Sky/ProceduralSky/ProceduralSky.hlsli"
#include "NativeTonemap.hlsli"

// uv: full-screen triangle UV (0,0 top-left). sunDirection: light-to-surface direction.
// hasEnvCube: sample envCube (linear HDR) instead of the procedural ComputeSkyColor.
float4 NativeShadeSky(float2 uv, float4x4 invViewProjection, TextureCube envCube, SamplerState envSampler,
                      bool hasEnvCube, float3 sunDirection, float sunIntensity, float3 sunColor, float exposure)
{
    // Reconstruct the view ray. Reverse-Z here as everywhere in this renderer: near = 1.0 and
    // far = 0.0, so the near point takes z = 1 and the far point z = 0.
    const float2 ndc = float2(uv.x * 2.0f - 1.0f, 1.0f - uv.y * 2.0f);
    const float4 nearH = mul(float4(ndc, 1.0f, 1.0f), invViewProjection);
    const float4 farH  = mul(float4(ndc, 0.0f, 1.0f), invViewProjection);
    if (abs(nearH.w) < 1e-7f || abs(farH.w) < 1e-7f) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }

    const float3 rayDir = normalize((farH.xyz / farH.w) - (nearH.xyz / nearH.w));

    if (hasEnvCube) {
        // Single mip (the samplers clamp to LOD 0), so an explicit LOD-0 sample avoids relying on
        // implicit screen-space derivatives across a full-screen triangle.
        // The cube holds linear HDR radiance well above 1.0, but this pass writes straight into an
        // 8-bit UNORM back buffer, so it needs the same ACES + gamma the native mesh shaders apply to
        // their lighting. ComputeSkyColor below is deliberately NOT tonemapped: it already returns
        // display-ready values, and running it through the curve a second time would wash it out.
        float3 skyRadiance = envCube.SampleLevel(envSampler, rayDir, 0.0f).rgb;
        skyRadiance = NativeTonemap(skyRadiance, exposure);
        skyRadiance = pow(saturate(skyRadiance), 1.0f / 2.2f);
        return float4(skyRadiance, 1.0f);
    }

    const float3 toSun = normalize(-sunDirection);
    return float4(ComputeSkyColor(rayDir, toSun, sunColor, sunIntensity), 1.0f);
}
