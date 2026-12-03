// DeferredDecal_PS.hlsl -- deferred (volume) decal: reconstructs the opaque surface under the pixel from the
// scene depth, moves it into the decal box and blends albedo / normal / roughness-metallic into the GBuffer
// before lighting (Persson 2011 "Volume Decals"; UE's DBuffer/GBuffer decals work the same way).
// Translucent surfaces are drawn after the GBuffer, so this decal never lands on them: it lands on the opaque
// surface behind them instead. That is the difference to the clustered forward decal (Doom 2016), which the
// surface shaders evaluate themselves.
//
// Shapes are procedural so the decal needs no texture asset: 0 paint (albedo + roughness, normal untouched),
// 1 dent (darkens the existing albedo, adds a bowl-and-rim normal; colour, roughness and metallic unused). The projection axis is the decal's local +Y.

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

// World direction of a local axis scaled to the box size: the plane row is axis / size.
float3 DecalAxisWorld(float4 row)
{
    return row.xyz / max(dot(row.xyz, row.xyz), 1e-12f);
}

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

    const float3 local = float3(dot(world, u_worldToDecalX.xyz) + u_worldToDecalX.w,
                                dot(world, u_worldToDecalY.xyz) + u_worldToDecalY.w,
                                dot(world, u_worldToDecalZ.xyz) + u_worldToDecalZ.w);
    // Sky (reverse-Z far plane is 0) and everything outside the box keep the GBuffer as is.
    if (depth <= 0.0f || any(abs(local) > 0.5f)) {
        discard;
    }

    const float3 axisY = normalize(u_worldToDecalY.xyz);
    // Surfaces facing away from the projector and the box's top / bottom ends fade out, so the decal does not
    // stretch down walls or show a hard cut where the box ends.
    const float angleFade = saturate((dot(geoN, axisY) - 0.2f) / 0.3f);
    const float endFade = 1.0f - smoothstep(0.4f, 0.5f, abs(local.y));

    const float r = 2.0f * length(local.xz); // 0 centre .. 1 inscribed circle
    const float shape = u_decalMaterial.w;
    float mask;
    float3 albedo = u_decalColor.rgb;
    float normalWeight = 0.0f;
    float albedoWeight = 1.0f;
    float materialWeight = 1.0f;
    float3 normal = geoN;
    if (shape < 0.5f) {
        // Paint splat: a disk whose edge wobbles with angle.
        const float angle = atan2(local.z, local.x);
        const float edge = 0.85f + 0.06f * sin(angle * 5.0f + 1.3f) + 0.04f * sin(angle * 11.0f);
        mask = 1.0f - smoothstep(edge - 0.04f, edge, r);
    } else {
        // Dent: a bowl (r < 0.7) with a raised rim (0.7..1). slope = dh/dr; the normal tilts against the slope
        // along the outward radial direction.
        const float slope = r < 0.7f ? sin(3.14159265f * r / 0.7f)
                                     : -0.6f * sin(3.14159265f * (r - 0.7f) / 0.3f);
        const float3 radial = local.x * DecalAxisWorld(u_worldToDecalX) + local.z * DecalAxisWorld(u_worldToDecalZ);
        const float radialLen = length(radial);
        const float3 radialDir = radialLen > 1e-6f ? radial / radialLen : float3(0.0f, 0.0f, 0.0f);
        normal = normalize(geoN - u_decalMaterial.z * slope * radialDir);
        // Darken the existing albedo (black blended in at 1 - factor, i.e. dst * factor) and keep its
        // roughness / metallic; the decal colour is not used.
        albedo = 0.0f;
        albedoWeight = 1.0f - lerp(0.45f, 1.0f, saturate(r / 0.7f));
        materialWeight = 0.0f;
        mask = 1.0f - smoothstep(0.85f, 1.0f, r);
        normalWeight = 1.0f;
    }

    const float alpha = saturate(u_decalColor.a * mask * angleFade * endFade);
    DecalOutput o;
    o.albedo = float4(albedo, alpha * albedoWeight);
    o.normal = float4(normal * 0.5f + 0.5f, alpha * normalWeight);
    o.material = float4(u_decalMaterial.x, u_decalMaterial.y, 0.0f, alpha * materialWeight);
    return o;
}
