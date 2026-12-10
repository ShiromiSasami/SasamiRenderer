// DeferredDecal_PS.hlsl -- deferred (volume) decal: reconstructs the opaque surface under the pixel from the
// scene depth, moves it into the decal box and blends albedo / normal / roughness-metallic into the GBuffer
// before lighting (Persson 2011 "Volume Decals"; UE's DBuffer/GBuffer decals work the same way).
// Translucent surfaces are drawn after the GBuffer, so this decal never lands on them: it lands on the opaque
// surface behind them instead. That is the difference to the clustered forward decal (ClusteredDecal.hlsli,
// Doom 2016), which the surface shaders evaluate themselves. The procedural shapes are in DecalShape.hlsli.

#include "DecalShape.hlsli"

Texture2D<float> SceneDepthTex : register(t11);

cbuffer DecalCB : register(b0)
{
    row_major float4x4 u_decalToClip; // decal unit box -> clip (used by the VS)
    row_major float4x4 u_clipToWorld; // inverse view-projection
    float4 u_decalColor;              // rgb linear albedo, a opacity
    float4 u_decalMaterial;           // x roughness, y metallic, z normal strength, w shape
    float4 u_worldToDecalX;           // local.x = dot(world, xyz) + w (axis / size, so the box is [-0.5, 0.5])
    float4 u_worldToDecalY;
    float4 u_worldToDecalZ;
    float4 u_cameraPos;               // xyz world camera position
};

struct DecalOutput
{
    float4 albedo   : SV_TARGET0; // GBufferAlbedo, rgb written
    float4 normal   : SV_TARGET1; // GBufferNormal, rgb written (w keeps the camera distance)
    float4 material : SV_TARGET2; // GBufferMaterial, rg written (roughness, metallic)
};

DecalOutput PSMain(float4 svPos : SV_Position)
{
    uint width, height;
    SceneDepthTex.GetDimensions(width, height);
    const float depth = SceneDepthTex.Load(int3(int2(svPos.xy), 0));
    const float2 uv = svPos.xy / float2(width, height);
    const float4 worldH = mul(float4(uv.x * 2.0f - 1.0f, (1.0f - uv.y) * 2.0f - 1.0f, depth, 1.0f), u_clipToWorld);
    const float3 world = worldH.xyz / max(worldH.w, 1e-6f);

    // Derivatives before any discard. The face normal from them is flat per triangle of the depth surface,
    // which is what the angle fade and the dent need (the GBuffer normal is a render target here).
    float3 geoN = normalize(cross(ddy(world), ddx(world)));
    if (dot(geoN, u_cameraPos.xyz - world) < 0.0f) {
        geoN = -geoN;
    }

    // Sky (reverse-Z far plane is 0) and everything outside the box keep the GBuffer as is.
    DecalBlend b;
    if (depth <= 0.0f ||
        !EvaluateDecal(world, geoN, u_worldToDecalX, u_worldToDecalY, u_worldToDecalZ, u_decalColor,
                       u_decalMaterial, b)) {
        discard;
    }

    DecalOutput o;
    o.albedo = float4(b.albedo, b.albedoAlpha);
    o.normal = float4(b.normal * 0.5f + 0.5f, b.normalAlpha);
    o.material = float4(b.roughMetal, 0.0f, b.materialAlpha);
    return o;
}
