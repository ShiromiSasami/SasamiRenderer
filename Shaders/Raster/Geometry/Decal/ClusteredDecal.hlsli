// ClusteredDecal.hlsli -- clustered forward decals (`render.decal clustered`). The CPU bins each decal box into
// screen tiles and log-depth bins (Source/Renderer/Scene/ClusteredDecals.cpp, after Doom 2016 and Drobot 2017
// "Improved Culling for Tiled and Clustered Rendering") and writes the masks and decal rows into LightCB. A
// surface shader looks up its own tile and bin, ANDs the two masks and blends only the decals left, so the same
// decal lands on opaque surfaces (GBufferEncode.hlsli) and on translucent ones (CookTorranceGGX_PS.hlsl), which
// the deferred decal cannot reach. Needs Shared/Common/LightCB.hlsli included first.

#ifndef SASAMI_CLUSTERED_DECAL_INCLUDED
#define SASAMI_CLUSTERED_DECAL_INCLUDED

#include "Raster/Geometry/Decal/DecalShape.hlsli"

// Decals whose tile and depth bin both contain worldPos (bit i = decal i); 0 when the mode is off.
uint ClusteredDecalMask(float3 worldPos)
{
    if (u_decalParams.x < 0.5f) {
        return 0u;
    }
    // Same projection and rounding as WriteClusteredDecals.
    const float4 clip = mul(float4(worldPos, 1.0f), u_cameraPV);
    if (clip.w <= 1e-4f) {
        return 0u;
    }
    const float2 ndc = clip.xy / clip.w;
    const int tx = clamp((int)floor((ndc.x * 0.5f + 0.5f) * CLUSTERED_DECAL_TILES_X), 0, CLUSTERED_DECAL_TILES_X - 1);
    const int ty = clamp((int)floor((0.5f - 0.5f * ndc.y) * CLUSTERED_DECAL_TILES_Y), 0, CLUSTERED_DECAL_TILES_Y - 1);
    const int bin = clamp((int)floor(log(max(clip.w, 1e-4f) / u_decalParams.z) * u_decalParams.y), 0,
                          CLUSTERED_DECAL_DEPTH_BINS - 1);
    const uint tile = (uint)(ty * CLUSTERED_DECAL_TILES_X + tx);
    return u_decalTileMask[tile >> 2][tile & 3] & u_decalBinMask[(uint)bin >> 2][(uint)bin & 3];
}

// Blends every decal over worldPos into the surface, in placement order like the deferred pass. geoN is the
// geometric normal (flipped here to face the camera). Returns the summed paint coverage (0..1), which
// translucent shaders use to make painted areas opaque.
float ApplyClusteredDecals(float3 worldPos, float3 geoN, inout float3 albedo, inout float3 N,
                           inout float roughness, inout float metallic)
{
    uint mask = ClusteredDecalMask(worldPos);
    if (mask == 0u) {
        return 0.0f;
    }
    geoN = normalize(geoN);
    if (dot(geoN, u_cameraPos.xyz - worldPos) < 0.0f) {
        geoN = -geoN;
    }
    float coverage = 0.0f;
    [loop]
    while (mask != 0u) {
        const uint i = firstbitlow(mask);
        mask &= mask - 1u;
        const uint row = i * CLUSTERED_DECAL_ROWS;
        DecalBlend b;
        if (!EvaluateDecal(worldPos, geoN, u_decalRows[row], u_decalRows[row + 1], u_decalRows[row + 2],
                           u_decalRows[row + 3], u_decalRows[row + 4], b)) {
            continue;
        }
        albedo = lerp(albedo, b.albedo, b.albedoAlpha);
        N = normalize(lerp(N, b.normal, b.normalAlpha));
        roughness = lerp(roughness, b.roughMetal.x, b.materialAlpha);
        metallic = lerp(metallic, b.roughMetal.y, b.materialAlpha);
        coverage = lerp(coverage, 1.0f, b.coverage);
    }
    return coverage;
}

#endif
