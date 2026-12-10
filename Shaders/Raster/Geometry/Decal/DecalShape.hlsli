// DecalShape.hlsli -- the procedural decal shapes, shared by the deferred decal (DeferredDecal_PS.hlsl, blends
// into the GBuffer) and the clustered forward decals (ClusteredDecal.hlsli, blended in the surface shaders), so
// both modes draw the same decal.
//
// Shapes need no texture asset: 0 paint (albedo + roughness, normal untouched), 1 dent (darkens the existing
// albedo, adds a bowl-and-rim normal; colour, roughness and metallic unused). The projection axis is the decal's
// local +Y.

#ifndef SASAMI_DECAL_SHAPE_INCLUDED
#define SASAMI_DECAL_SHAPE_INCLUDED

// What a decal does to a surface: each target is lerp(dst, value, alpha).
struct DecalBlend
{
    float3 albedo;
    float albedoAlpha;
    float3 normal;     // world, unit
    float normalAlpha;
    float2 roughMetal; // roughness, metallic
    float materialAlpha;
    float coverage;    // how opaque the decal makes a translucent surface (paint only)
};

// World direction of a local axis scaled to the box size: the plane row is axis / size.
float3 DecalAxisWorld(float4 row)
{
    return row.xyz / max(dot(row.xyz, row.xyz), 1e-12f);
}

// rowX..Z: world-to-decal rows (local = dot(world, row.xyz) + row.w); color rgb albedo, a opacity;
// material x roughness, y metallic, z normal strength, w shape. geoN must face the camera.
// Returns false outside the box (b untouched).
bool EvaluateDecal(float3 world, float3 geoN, float4 rowX, float4 rowY, float4 rowZ, float4 color,
                   float4 material, out DecalBlend b)
{
    b = (DecalBlend)0;
    const float3 local = float3(dot(world, rowX.xyz) + rowX.w,
                                dot(world, rowY.xyz) + rowY.w,
                                dot(world, rowZ.xyz) + rowZ.w);
    if (any(abs(local) > 0.5f)) {
        return false;
    }

    const float3 axisY = normalize(rowY.xyz);
    // Surfaces facing away from the projector and the box's top / bottom ends fade out, so the decal does not
    // stretch down walls or show a hard cut where the box ends.
    const float angleFade = saturate((dot(geoN, axisY) - 0.2f) / 0.3f);
    const float endFade = 1.0f - smoothstep(0.4f, 0.5f, abs(local.y));

    const float r = 2.0f * length(local.xz); // 0 centre .. 1 inscribed circle
    const float shape = material.w;
    float mask;
    float3 albedo = color.rgb;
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
        const float3 radial = local.x * DecalAxisWorld(rowX) + local.z * DecalAxisWorld(rowZ);
        const float radialLen = length(radial);
        const float3 radialDir = radialLen > 1e-6f ? radial / radialLen : float3(0.0f, 0.0f, 0.0f);
        normal = normalize(geoN - material.z * slope * radialDir);
        // Darken the existing albedo (black blended in at 1 - factor, i.e. dst * factor) and keep its
        // roughness / metallic; the decal colour is not used.
        albedo = 0.0f;
        albedoWeight = 1.0f - lerp(0.45f, 1.0f, saturate(r / 0.7f));
        materialWeight = 0.0f;
        mask = 1.0f - smoothstep(0.85f, 1.0f, r);
        normalWeight = 1.0f;
    }

    const float alpha = saturate(color.a * mask * angleFade * endFade);
    b.albedo = albedo;
    b.albedoAlpha = alpha * albedoWeight;
    b.normal = normal;
    b.normalAlpha = alpha * normalWeight;
    b.roughMetal = material.xy;
    b.materialAlpha = alpha * materialWeight;
    b.coverage = shape < 0.5f ? alpha : 0.0f;
    return true;
}

#endif
