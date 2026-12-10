// DepthSplit_PS.hlsl -- split view (DepthSplitRenderPass). Drawn over the finished back buffer with a
// scissor that starts at the divider, so the final image stays on the left and one input of the same
// frame and camera shows on the right: the scene depth, or the GBuffer target bound at t0 (mode in
// u_view.x = SplitViewMode, RenderSettings.h).
//
// Reverse-Z perspective (ViewProjection.h BuildPerspectiveReverseZ): d = n (f - z) / (z (f - n)), so the
// view depth is z = n f / (d (f - n) + n). Shown linearly from white at the near plane to black at the range
// distance (u_split.w, render.depthsplit); the sky (d = 0, z = f) is black unless the range exceeds the far
// plane. A log mapping over near..far was tried first and left a 500 m far plane's indoor scene one flat grey.
// Orthographic cameras are not handled.
//
// The GBuffer views are written straight to the SDR back buffer, so they skip the tone map and exposure
// that the full-screen `render.gbuffer` views go through: colours (albedo, emissive, specular workflow)
// get only the sRGB encode, data (normal, roughness, metallic, AO) is written as stored. Sky pixels
// (depth 0) are black.

#include "Raster/Lighting/PBR/PBR_BRDF.hlsli"

Texture2D<float4> ViewTex : register(t0);
Texture2D<float4> SceneDepthTex : register(t11);

cbuffer DepthSplitCB : register(b0)
{
    row_major float4x4 u_unused0; // camera-CB layout padding, unused by this pass
    row_major float4x4 u_unused1; // camera-CB layout padding, unused by this pass
    float4 u_split;               // x divider x in render-target pixels, y near, z far, w range (black) distance
    float4 u_view;                // x SplitViewMode
};

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

// The inputs are at render size (smaller than the back buffer when render.upscale < 1), and runtime AO
// can be smaller still, so each texture is addressed through its own size.
float4 LoadAtUv(Texture2D<float4> tex, float2 uv)
{
    uint width, height;
    tex.GetDimensions(width, height);
    const uint2 pixel = min(uint2(saturate(uv) * float2(width, height)), uint2(width, height) - 1u);
    return tex.Load(int3(pixel, 0));
}

// IEC 61966-2-1 sRGB encode, as LinearToSrgb in ToneMap_PS.hlsl.
float3 EncodeSrgb(float3 color)
{
    const float3 c = saturate(color);
    return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

float4 PSMain(PSInput input) : SV_TARGET
{
    // 2 px divider: the scissor begins one pixel left of u_split.x.
    if (input.pos.x < u_split.x + 1.0) {
        return float4(1.0, 1.0, 1.0, 1.0);
    }

    const float d = LoadAtUv(SceneDepthTex, input.uv).r;
    const int mode = (int)(u_view.x + 0.5);
    if (mode == 0) {
        const float n = u_split.y;
        const float f = u_split.z;
        const float z = n * f / (d * (f - n) + n);
        const float shade = 1.0 - saturate((z - n) / (u_split.w - n));
        return float4(shade.xxx, 1.0);
    }
    if (d <= 0.0) {
        return float4(0.0, 0.0, 0.0, 1.0);
    }

    const float4 s = LoadAtUv(ViewTex, input.uv);
    float3 color = float3(0.0, 0.0, 0.0);
    if (mode == 1) color = EncodeSrgb(s.rgb);           // albedo
    else if (mode == 2) color = saturate(s.rgb);        // normal, stored as N * 0.5 + 0.5
    else if (mode == 3) color = saturate(s.r).xxx;      // roughness
    else if (mode == 4) color = saturate(s.g).xxx;      // metallic
    else if (mode == 5) color = saturate(s.b).xxx;      // material AO
    else if (mode == 6) color = saturate(s.r).xxx;      // runtime AO (SSAO / GTAO / RTAO)
    else if (mode == 7) color = EncodeSrgb(s.rgb);      // emissive, clipped at 1
    else if (mode == 8) color = EncodeSrgb(s.rgb);      // specular workflow rgb (F0, toon face lit factor)
    else if (mode == 9) {
        // Shading selector in .a, the same flat colours as `render.gbuffer ShadingModel` (without its N.L).
        const float selector = s.a;
        color = float3(0.5, 0.5, 0.5);                                                      // metal-rough
        if (IsStylizedPbrShading(selector)) color = float3(0.7, 0.3, 1.0);                  // stylized PBR
        else if (IsSpecularGlossinessWorkflow(selector)) color = float3(0.0, 0.8, 0.9);     // spec-gloss
        else if (IsToonFaceShading(selector)) color = float3(1.0, 0.45, 0.7);               // toon face
        else if (IsToonHairShading(selector)) color = float3(0.3, 0.9, 0.3);                // toon hair
        else if (IsToonShading(selector)) color = float3(1.0, 0.6, 0.1);                    // toon
        else if (IsSubsurfaceShading(selector)) color = float3(0.9, 0.2, 0.2);              // subsurface
        else if (IsClearCoatShading(selector)) color = float3(0.2, 0.4, 1.0);               // clear coat
        else if (IsSheenShading(selector)) color = float3(0.6, 1.0, 0.8);                   // sheen
        else if (IsAnisotropicShading(selector)) color = float3(1.0, 0.9, 0.2);             // anisotropic
        else if (IsIridescenceShading(selector)) color = float3(0.9, 0.9, 1.0);             // iridescence
    }
    return float4(color, 1.0);
}
