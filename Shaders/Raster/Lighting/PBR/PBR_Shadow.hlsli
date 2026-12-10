#ifndef SASAMI_PBR_SHADOW_HLSLI
#define SASAMI_PBR_SHADOW_HLSLI

#include "Shared/Common/MicroShadowing.hlsli"

// 16-tap Poisson disk kernel (van der Corput layout, unit disk).
// Gives soft, alias-free shadow edges when combined with per-pixel rotation.
static const float2 kPoisson16[16] =
{
    float2(-0.94201624f, -0.39906216f), float2( 0.94558609f, -0.76890725f),
    float2(-0.09418410f, -0.92938870f), float2( 0.34495938f,  0.29387760f),
    float2(-0.91588581f,  0.45771432f), float2(-0.81544232f, -0.87912464f),
    float2(-0.38277543f,  0.27676845f), float2( 0.97484398f,  0.75648379f),
    float2( 0.44323325f, -0.97511554f), float2( 0.53742981f, -0.47373420f),
    float2(-0.26496911f, -0.41893023f), float2( 0.79197514f,  0.19090188f),
    float2(-0.24188840f,  0.99706507f), float2(-0.81409955f,  0.91437590f),
    float2( 0.19984126f,  0.78641367f), float2( 0.14383161f, -0.14100790f),
};

// PCSS (Fernando 2005) for a directional light with angular diameter theta: a caster at light
// distance dz above the receiver widens the penumbra to dz * 2 tan(theta / 2), so the PCF disk
// radius is dz * tan(theta / 2) (u_shadowSoftParams.x). The cascades are orthographic, so NDC z
// is linear in light distance and 1 / |dz/dworld| (column 2 of u_lightVP) gives metres per unit z.
// Blocker search: the same rotated Poisson taps over the widest disk any caster between the
// receiver and the light plane (reverse-Z depth 1) could need, averaging raw depths that are
// nearer the light than the biased receiver. Returns the PCF radius in this cascade's texels,
// never below the fixed-radius PCF's baseRadius and never above u_shadowSoftParams.y.
float ShadowPcssRadius(float2 suv, float receiverDepth, int cascadeIndex, float2 texel, float texelWorld,
                       float baseRadius, float sa, float ca)
{
    const float3 dzdw = float3(u_lightVP[cascadeIndex]._13, u_lightVP[cascadeIndex]._23, u_lightVP[cascadeIndex]._33);
    const float texelsPerDepth = u_shadowSoftParams.x / (max(length(dzdw), 1e-8) * texelWorld);
    const float maxRadius = max(u_shadowSoftParams.y, baseRadius);
    const float searchRadius = clamp((1.0 - receiverDepth) * texelsPerDepth, baseRadius, maxRadius);

    uint width, height, slices;
    ShadowMapTex.GetDimensions(width, height, slices);
    const int2 lastTexel = int2(width, height) - 1;

    float blockerSum = 0.0;
    float blockerCount = 0.0;
    [unroll]
    for (int k = 0; k < 16; ++k)
    {
        float2 d  = kPoisson16[k];
        float2 rd = float2(ca * d.x - sa * d.y, sa * d.x + ca * d.y) * searchRadius;
        float3 tc = ShadowCascadeTexCoord(saturate(suv + rd * texel), cascadeIndex);
        int2   p  = clamp(int2(tc.xy * float2(width, height)), int2(0, 0), lastTexel);
        float  z  = ShadowMapTex.Load(int4(p, (int)tc.z, 0)).r;
        // Reverse-Z: a caster is nearer the light, so its depth is larger than the receiver's.
        if (z > receiverDepth) {
            blockerSum += z;
            blockerCount += 1.0;
        }
    }
    // No caster found: keep the fixed-radius PCF rather than call it lit, so a thin caster the
    // 16 search taps stepped over still shades as it did without PCSS.
    if (blockerCount <= 0.0) {
        return baseRadius;
    }
    const float blockerDepth = blockerSum / blockerCount;
    return clamp((blockerDepth - receiverDepth) * texelsPerDepth, baseRadius, maxRadius);
}

// beyondLastSplit: the pixel lies past the last cascade split and borrows the last cascade (see
// ShadowVisibility). Inside the splits the cascade's depth slab encloses the receiver by
// construction (LightSystem::BuildDirectionalShadowPassContext), but past them a receiver can
// project outside it, and a reverse-Z depth below 0 would compare as shadowed everywhere.
float SampleShadowCascade(float3 worldPos, float3 normal, float3 lightDir, int cascadeIndex, float NdotL,
                          bool beyondLastSplit)
{
    // u_shadowCascadeParams.z (m_shadowNormalBias) is a world-space offset, and it was applied
    // identically to every cascade. Each further cascade covers more world per shadow texel, so
    // the same absolute offset lifts the sample proportionally less clear of the surface and the
    // far cascades acne while cascade 0 is correctly tuned. Scale by how much coarser this
    // cascade's texel is than cascade 0's, which leaves cascade 0 exactly as it was.
    const float baseTexelWorld = max(u_shadowCascadeTexelSize[0].x, 1e-6);
    const float texelWorld     = max(u_shadowCascadeTexelSize[cascadeIndex].x, 1e-6);
    float normalBias = max(u_shadowCascadeParams.z, 0.0) * (texelWorld / baseTexelWorld);
    float3 biasedWorldPos = worldPos + normal * normalBias;
    float4 lightPos = mul(float4(biasedWorldPos, 1.0), u_lightVP[cascadeIndex]);
    float3 sc = lightPos.xyz / max(lightPos.w, 1e-6);
    float2 suv = float2(sc.x * 0.5 + 0.5, -sc.y * 0.5 + 0.5);  // NDC->UV (Y flipped)
    float  sdepth = sc.z;
    if (any(suv < 0.0) || any(suv > 1.0)) return 1.0;
    if (beyondLastSplit && (sdepth < 0.0 || sdepth > 1.0)) return 1.0;

    float bias  = u_shadowCascadeTexelSize[cascadeIndex].z +
                        u_shadowCascadeTexelSize[cascadeIndex].w * (1.0 - saturate(NdotL));
    // Atlas cascades smaller than cascade 0 have larger texels in their own UV (info.y, 1 otherwise).
    float2 texel  = max(u_shadowParams.xy, float2(1e-5, 1e-5)) * u_shadowCascadeAtlasInfo[cascadeIndex].y;
    // PCF disk radius in texels (default 2.0) at cascade 0. u_shadowCascadeTexelSize.x is the
    // world-space size of one texel, so scaling by texel0 / texelN keeps the world footprint
    // of the kernel constant across cascades. Floored at the old 0.5 texel minimum.
    float  radius = max(max(u_shadowParams.z, 0.5) * (baseTexelWorld / texelWorld), 0.5);

    // Anchor the PCF rotation to the shadow-map texel instead of continuous UV.
    // Continuous-UV hashing changes whenever the camera-fitted light projection
    // moves, causing visible shadow shimmer during camera movement.
    float2 shadowTexel = floor(suv / texel + 0.5f);
    float2 cascadeSalt = float2(37.0f, 17.0f) * float(cascadeIndex + 1);
    float  angle = frac(sin(dot(shadowTexel + cascadeSalt, float2(12.9898f, 78.233f))) * 43758.5453f) * 6.28318f;
    float  sa = sin(angle), ca = cos(angle);
    if (u_shadowSoftParams.x > 0.0) {
        const float pcssRadius = ShadowPcssRadius(suv, sdepth + bias, cascadeIndex, texel, texelWorld, radius, sa, ca);
        // The bias above covers the fixed disk only. A wider disk reaches further up a receiver
        // tilted toward the light, whose own depth rises by (extra texels) * texelWorld *
        // tan(incline) metres there, so add that much (in depth units) or the receiver shadows
        // itself. It stays far below the caster's gap (radius / tan(angle / 2) texels of depth).
        const float nl = saturate(NdotL);
        const float tanIncline = min(sqrt(max(1.0 - nl * nl, 0.0)) / max(nl, 0.1), 10.0);
        const float3 dzdw = float3(u_lightVP[cascadeIndex]._13, u_lightVP[cascadeIndex]._23, u_lightVP[cascadeIndex]._33);
        bias += (pcssRadius - radius) * texelWorld * tanIncline * length(dzdw);
        radius = pcssRadius;
    }

    float acc = 0.0;
    [unroll]
    for (int k = 0; k < 16; ++k)
    {
        float2 d  = kPoisson16[k];
        float2 rd = float2(ca * d.x - sa * d.y, sa * d.x + ca * d.y) * radius;
        float2 uv = saturate(suv + rd * texel);
        // Reverse-Z: nearer means a LARGER depth, so the receiver is lit when it is at or
        // in front of the caster, and the bias has to push it toward the light by adding
        // rather than subtracting. ShadowCmp (GREATER_EQUAL, clamp) compares each texel
        // before filtering, so the bilinear footprint averages test results, not depths.
        acc += ShadowMapTex.SampleCmpLevelZero(ShadowCmp, ShadowCascadeTexCoord(uv, cascadeIndex), sdepth + bias);
    }
    return acc / 16.0;
}

// beyondLastSplit: as in SampleShadowCascade.
float SampleShadowVSMCascade(float3 worldPos, float3 normal, int cascadeIdx, bool beyondLastSplit)
{
    // Scaled per cascade for the same reason as SampleShadowCascade above: a constant world
    // offset that clears cascade 0's texel barely clears the far cascade's much larger one.
    const float baseTexelWorld = max(u_shadowCascadeTexelSize[0].x, 1e-6);
    const float texelWorld     = max(u_shadowCascadeTexelSize[cascadeIdx].x, 1e-6);
    float normalBias = max(u_shadowCascadeParams.z, 0.0) * (texelWorld / baseTexelWorld);
    float3 biasPos = worldPos + normal * normalBias;
    float4 lp = mul(float4(biasPos, 1.0), u_lightVP[cascadeIdx]);
    float3 sc = lp.xyz / max(lp.w, 1e-6);
    float2 uv = float2(sc.x * 0.5 + 0.5, -sc.y * 0.5 + 0.5);
    float  depth = sc.z;
    if (any(uv < 0.0) || any(uv > 1.0)) return 1.0;
    if (beyondLastSplit && (depth < 0.0 || depth > 1.0)) return 1.0;

    float4 stored = ShadowVSMTex.SampleLevel(LinearWrap, float3(uv, cascadeIdx), 0);
    float2 moments = stored.xy;
    float minVariance = u_vsmParams.z;
    if (u_vsmParams.w >= 0.5) {
        // Layered VSM (see ShadowVSM_PS.hlsl): test the receiver in the layer its depth falls in,
        // with the depth warped the same way. The warp stretches depth by 2, so the minimum
        // variance (given in unwarped depth units) scales by 4.
        const float layer = (depth >= 0.5) ? 1.0 : 0.0;
        moments = (layer > 0.5) ? stored.zw : stored.xy;
        depth = saturate(depth * 2.0 - layer);
        minVariance *= 4.0;
    }
    // Reverse-Z: lit when the receiver is at or in front of the stored mean depth.
    float p = (depth >= moments.x) ? 1.0 : 0.0;
    float variance = max(moments.y - moments.x * moments.x, minVariance);
    float d = depth - moments.x;
    float pMax = variance / (variance + d * d);
    float lbr = u_vsmParams.y;
    pMax = saturate((pMax - lbr) / max(1.0 - lbr, 1e-4));
    return max(p, pMax);
}

// The cascade splits are uploaded as reverse-Z NDC depth, which is hyperbolic in view depth, so
// a blend fraction taken in NDC space gives bands whose world width varies wildly with range.
// Unprojecting (0, 0, z, 1) through the inverse camera PV yields w = 1 / viewDepth, so the
// splits can be linearised here without any extra constant-buffer data.
float LinearViewDepthFromNdcZ(float ndcZ)
{
    float invW = mul(float4(0.0, 0.0, ndcZ, 1.0), u_invCameraPV).w;
    return 1.0 / max(invW, 1e-8);
}

// Blend weight of cascade (cascadeIndex + 1) over cascadeIndex, with the blend band measured
// as a fraction of the cascade's depth range in linear view depth. 0 outside the band.
float ComputeCascadeBlendFactor(float3 worldPos, int cascadeIndex)
{
    const float viewDepth = mul(float4(worldPos, 1.0), u_cameraPV).w;
    const float cascadeNear = LinearViewDepthFromNdcZ((cascadeIndex == 0) ? 1.0 : u_shadowCascadeSplits[cascadeIndex - 1]);
    const float cascadeFar = LinearViewDepthFromNdcZ(u_shadowCascadeSplits[cascadeIndex]);
    const float blendWidth = max((cascadeFar - cascadeNear) * u_shadowCascadeParams.y, 1e-4);
    const float blendStart = cascadeFar - blendWidth;
    return saturate((viewDepth - blendStart) / blendWidth);
}

float ShadowVisibilityVSM(float3 worldPos, float3 normal, float NdotL)
{
    float4 cameraClip = mul(float4(worldPos, 1.0), u_cameraPV);
    float cameraDepth = cameraClip.z / max(cameraClip.w, 1e-6);
    const int cascadeCount = max((int)(u_shadowCascadeParams.w + 0.5), 1);

    int cascadeIndex = -1;
    [unroll]
    for (int i = 0; i < DIRECTIONAL_SHADOW_CASCADE_COUNT; ++i) {
        if (i >= cascadeCount) break;
        // Reverse-Z makes cameraDepth decrease with distance, so the split list is
        // descending and the pixel belongs to the first cascade it is still in front of.
        if (cameraDepth >= u_shadowCascadeSplits[i]) {
            cascadeIndex = i;
            break;
        }
    }
    // Past the last split: borrow the last cascade, as ShadowVisibility does.
    const bool beyondLastSplit = cascadeIndex < 0;
    if (beyondLastSplit) {
        cascadeIndex = min(cascadeCount, DIRECTIONAL_SHADOW_CASCADE_COUNT) - 1;
    }

    float visibility = SampleShadowVSMCascade(worldPos, normal, cascadeIndex, beyondLastSplit);
    if (beyondLastSplit || cascadeIndex >= cascadeCount - 1) return visibility;

    const float t = ComputeCascadeBlendFactor(worldPos, cascadeIndex);
    if (t <= 0.0) return visibility;

    const float nextVis = SampleShadowVSMCascade(worldPos, normal, cascadeIndex + 1, false);
    return lerp(visibility, nextVis, t);
}

// Cascade choice, split out of ShadowVisibility so the ShadowCascadeIndex debug view can
// report which cascade a pixel samples without restating the selection rule. Returns -1 when
// the pixel falls past the last split; ShadowVisibility then borrows the last cascade.
// cameraDepth is handed back because the cascade-blend below needs the same value.
int SelectShadowCascade(float3 worldPos, out float cameraDepth)
{
    float4 cameraClip = mul(float4(worldPos, 1.0), u_cameraPV);
    cameraDepth = cameraClip.z / max(cameraClip.w, 1e-6);
    const int cascadeCount = max((int)(u_shadowCascadeParams.w + 0.5), 1);

    [unroll]
    for (int i = 0; i < DIRECTIONAL_SHADOW_CASCADE_COUNT; ++i) {
        if (i >= cascadeCount) {
            break;
        }
        // See the VSM path above: reverse-Z makes the split list descending.
        if (cameraDepth >= u_shadowCascadeSplits[i]) {
            return i;
        }
    }
    return -1;
}

int SelectShadowCascade(float3 worldPos)
{
    float unusedDepth;
    return SelectShadowCascade(worldPos, unusedDepth);
}

// Flat per-cascade colours for the ShadowCascadeIndex debug view. Kept beside the selection
// rule so the two cannot drift: red/green/blue/yellow for cascades 0..3, magenta for a pixel
// past the last split (ShadowVisibility samples the last cascade there, lit where it has no data).
float3 ShadowCascadeDebugColor(float3 worldPos)
{
    const int cascadeIndex = SelectShadowCascade(worldPos);
    if (cascadeIndex == 0) { return float3(1.0, 0.0, 0.0); }
    if (cascadeIndex == 1) { return float3(0.0, 1.0, 0.0); }
    if (cascadeIndex == 2) { return float3(0.0, 0.0, 1.0); }
    if (cascadeIndex == 3) { return float3(1.0, 1.0, 0.0); }
    return float3(1.0, 0.0, 1.0);
}

float ShadowVisibility(float3 worldPos, float3 normal, float3 lightDir, float NdotL)
{
    // u_dirColor.w: directional shadow source mode (see LightCBData.h / LightSystem::
    // SetDirectionalShadowSourceState). 2 = SWRT is enabled but its texture is not trustworthy
    // this frame (never rendered / stale fallback bound at ShadowMapTex) - stay unshadowed
    // rather than sample it. 0 (raster) and 1 (SWRT, trustworthy) both fall through unchanged:
    // when SWRT is active, LightSystem::BuildStableDirectionalShadowPassContext already uploads
    // cascadeCount == 1, so the existing cascade-selection loop below naturally samples cascade
    // index 0 (the single SWRT-rendered light-space slice) without any further branching.
    if (u_dirColor.w > 1.5) {
        return 1.0;
    }

    if (u_vsmParams.x > 1.5) {
        return ShadowVisibilityVSM(worldPos, normal, NdotL);
    }

    float cameraDepth;
    int cascadeIndex = SelectShadowCascade(worldPos, cameraDepth);
    const int cascadeCount = max((int)(u_shadowCascadeParams.w + 0.5), 1);
    // Past the last split the pixel used to return fully lit, so a surface lit up the moment the
    // camera moved it across that camera-relative boundary. The last cascade is fitted to the
    // bounding sphere of its frustum slice, so it still covers some of the ground past the split:
    // sample it there instead (user decision 2026-11-08, task 20260830-todo116 option a). Where
    // the receiver falls outside its square or depth slab the result stays 1.0 (no data).
    const bool beyondLastSplit = cascadeIndex < 0;
    if (beyondLastSplit) {
        cascadeIndex = min(cascadeCount, DIRECTIONAL_SHADOW_CASCADE_COUNT) - 1;
    }

    float visibility = SampleShadowCascade(worldPos, normal, lightDir, cascadeIndex, NdotL, beyondLastSplit);
    if (beyondLastSplit || cascadeIndex >= cascadeCount - 1) {
        return visibility;
    }

    const float t = ComputeCascadeBlendFactor(worldPos, cascadeIndex);
    if (t <= 0.0) {
        return visibility;
    }

    const float nextVisibility = SampleShadowCascade(worldPos, normal, lightDir, cascadeIndex + 1, NdotL, false);
    return lerp(visibility, nextVisibility, t);
}

// Distance in metres the directional light travels inside the surface before reaching worldPos, read
// from the raster CSM as in Jimenez et al. 2010 "Real-Time Realistic Skin Translucency": the map holds
// the light-side surface (the shadow pass culls nothing), so (its depth - this point's depth) / |dz/dworld|
// is the thickness. Jimenez first moves the point into the surface; that is left out here because half a
// cascade texel (about 1 cm) is more than a thin part is thick. A lit pixel then reads -1 (its own depth
// is biased away from the light) or, near a silhouette, a small thickness from the next texel; the caller's
// wrap term is 0 for N.L above 0.3, so only grazing pixels can pick that up. One texel, no filtering and
// no blend across cascade borders, so the thickness can step there. The stored depth carries the shadow
// raster's depth bias (ShadowRasterizerState.h, pushed away from the light), so parts read that much thinner.
// Returns -1 where there is nothing to compare: SWRT or VSM shadows, outside the cascade square or depth
// slab, or nothing nearer the light than the point (shadows cleared, or the object casts no shadow).
float DirectionalShadowThickness(float3 worldPos)
{
    // Unlike ShadowVisibility, mode 1 (trustworthy SWRT) is skipped too: its single slice is not the raster depth.
    if (u_dirColor.w > 0.5 || u_vsmParams.x > 1.5) {
        return -1.0;
    }
    int cascadeIndex = SelectShadowCascade(worldPos);
    if (cascadeIndex < 0) {
        cascadeIndex = min(max((int)(u_shadowCascadeParams.w + 0.5), 1), DIRECTIONAL_SHADOW_CASCADE_COUNT) - 1;
    }
    const float4 lightPos = mul(float4(worldPos, 1.0), u_lightVP[cascadeIndex]);
    const float3 sc = lightPos.xyz / max(lightPos.w, 1e-6);
    const float2 suv = float2(sc.x * 0.5 + 0.5, -sc.y * 0.5 + 0.5);
    if (any(suv < 0.0) || any(suv > 1.0) || sc.z < 0.0 || sc.z > 1.0) {
        return -1.0;
    }
    uint width, height, slices;
    ShadowMapTex.GetDimensions(width, height, slices);
    const float3 tc = ShadowCascadeTexCoord(suv, cascadeIndex);
    const int2 p = clamp(int2(tc.xy * float2(width, height)), int2(0, 0), int2(width, height) - 1);
    // Reverse-Z: the light-side surface is nearer the light, so its depth is larger.
    const float casterDepth = ShadowMapTex.Load(int4(p, (int)tc.z, 0)).r;
    if (casterDepth <= sc.z) {
        return -1.0;
    }
    const float3 dzdw = float3(u_lightVP[cascadeIndex]._13, u_lightVP[cascadeIndex]._23, u_lightVP[cascadeIndex]._33);
    return (casterDepth - sc.z) / max(length(dzdw), 1e-8);
}

float SamplePointShadow(float3 worldPos, float3 normal, float3 lightPos, int shadowIndex)
{
    if (u_pointShadowParams.z <= 0.5 || shadowIndex < 0) {
        return 1.0;
    }
    int clampedIndex = min(max(shadowIndex, 0), MAX_POINT_SHADOWS - 1);

    float dist = length(worldPos - lightPos);
    float3 biasedWorldPos = worldPos + normal * (u_pointShadowParams.y * dist);

    float3 d = biasedWorldPos - lightPos;
    float3 ad = abs(d);
    uint faceIndex;
    if (ad.x >= ad.y && ad.x >= ad.z) {
        faceIndex = (d.x >= 0.0) ? 0 : 1;
    } else if (ad.y >= ad.x && ad.y >= ad.z) {
        faceIndex = (d.y >= 0.0) ? 2 : 3;
    } else {
        faceIndex = (d.z >= 0.0) ? 4 : 5;
    }

    float4 sc = mul(float4(biasedWorldPos, 1.0), u_pointLightVP[clampedIndex * 6 + faceIndex]);
    sc.xyz /= sc.w;
    float2 shadowUV = sc.xy * 0.5 + 0.5;
    shadowUV.y = 1.0 - shadowUV.y;
    float shadowDepth = sc.z + u_pointShadowParams.x; // depth bias (added: reverse-Z pushes toward the light)

    if (!(all(shadowUV >= 0.0) && all(shadowUV <= 1.0) && sc.w > 0.0)) {
        return 1.0;
    }

    // The six faces are tiles of the local shadow atlas (LightCB u_pointShadowAtlasRect).
    const float4 atlasRect = u_pointShadowAtlasRect[clampedIndex];
    if (atlasRect.w <= 0.0) {
        return 1.0;
    }
    float texelSize = 1.0 / atlasRect.w;
    float shadowSum = 0.0;
    [unroll] for (int sy = -1; sy <= 1; ++sy)
    [unroll] for (int sx = -1; sx <= 1; ++sx)
    {
        // Compare-then-average: SampleCmpLevelZero runs the depth test per texel and
        // returns the filtered *occlusion*. Sampling the depth map with a plain linear
        // sampler and thresholding afterwards would interpolate depth values instead,
        // which is not PCF and cannot produce a correct penumbra.
        // LocalShadowAtlasTexCoord clamps each tap inside this face's tile, so an edge tap
        // stays on this cube face rather than reading a neighbouring tile (the range test
        // above only guards the centre tap, not these eight neighbours).
        float2 tapUV = shadowUV + float2(sx, sy) * texelSize;
        shadowSum += PointShadowMapTex.SampleCmpLevelZero(ShadowCmp, LocalShadowAtlasTexCoord(tapUV, atlasRect, (int)faceIndex), shadowDepth).r;
    }
    return shadowSum / 9.0;
}

// Spot light shadow, 3x3 PCF. Shares one definition with the deferred path: this block
// used to be copy-pasted into CookTorranceGGX_PS.hlsl and DeferredLighting_PS.hlsl, where
// the two copies could silently drift apart.
// SpotShadowMapTex / u_spotLightVP / u_spotShadowParams are declared by the including shader.
float SampleSpotShadow(float3 worldPos, float3 normal, float distToLight, int shadowIndex)
{
    if (shadowIndex < 0 || u_spotShadowParams.z <= 0.5) {
        return 1.0;
    }
    int clampedIndex = min(max(shadowIndex, 0), MAX_SPOT_SHADOWS - 1);

    float3 biasedWorldPos = worldPos + normal * (u_spotShadowParams.y * distToLight);
    float4 sc = mul(float4(biasedWorldPos, 1.0), u_spotLightVP[clampedIndex]);
    sc.xyz /= sc.w;
    float2 shadowUV = sc.xy * 0.5 + 0.5;
    shadowUV.y = 1.0 - shadowUV.y;
    float shadowDepth = sc.z + u_spotShadowParams.x; // depth bias (added: reverse-Z pushes toward the light)

    if (!(all(shadowUV >= 0.0) && all(shadowUV <= 1.0) && sc.w > 0.0)) {
        return 1.0;
    }

    const float4 atlasRect = u_spotShadowAtlasRect[clampedIndex];
    if (atlasRect.w <= 0.0) {
        return 1.0;
    }
    float texelSize = 1.0 / atlasRect.w;
    float shadowSum = 0.0;
    [unroll] for (int sy = -1; sy <= 1; ++sy)
    [unroll] for (int sx = -1; sx <= 1; ++sx)
    {
        // Compare-then-average, clamped inside the light's atlas tile; see SamplePointShadow
        // above for why thresholding a linearly-filtered depth is not PCF.
        float2 tapUV = shadowUV + float2(sx, sy) * texelSize;
        shadowSum += SpotShadowMapTex.SampleCmpLevelZero(ShadowCmp, LocalShadowAtlasTexCoord(tapUV, atlasRect, 0), shadowDepth).r;
    }
    return shadowSum / 9.0;
}

// The contact shadow march lives in its own header so the contact-shadow mask pass can use it
// without declaring the shadow-map textures above.
#include "Raster/Lighting/PBR/PBR_ContactShadow.hlsli"

#endif // SASAMI_PBR_SHADOW_HLSLI
