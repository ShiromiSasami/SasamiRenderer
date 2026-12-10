// VolumetricCloud_PS.hlsl
//
// Path-tracing style volumetric cloud via raymarching.
//
// Pipeline:
//   1. Reconstruct world-space ray from screen UV + inverse VP.
//   2. Intersect with a horizontal cloud slab (baseAlt .. topAlt).
//   3. March 64 steps through the slab sampling Worley+FBM density.
//   4. For each non-empty step fire 8 shadow-march samples toward the sun
//      to accumulate Beer-Lambert self-shadow (path-tracing style single
//      scattering with multiple-scattering energy powder approximation).
//   5. Apply Henyey-Greenstein anisotropic phase function.
//   6. Output RGBA; alpha = 1 - transmittance 竊・alpha-blended over bg.
//
// CB layout (matches PushCameraCB(mvp=invVP, world, extra0, extra1, extra2)):
//   u_invVP     : inverse view-projection (row-major, row-vector convention)
//   u_worldData : packed params (see field comments below)
//   u_renderSize: xy = viewport size, zw = reserved

cbuffer VolumetricCloudCB : register(b0)
{
    row_major float4x4 u_invVP;      // invVP for ray reconstruction
    row_major float4x4 u_worldData;  // row0: camPos.xyz, time
                                     // row1: sunDir.xyz (toward sun), sunIntensity
                                     // row2: sunColor.rgb, cloudCover [0..1]
                                     // row3: cloudDensity, windSpeed, cloudBaseAlt(m), cloudTopAlt(m)
    float4 u_renderSize;             // x=width, y=height, z=1/width, w=1/height
    float4 u_extra1;                 // 1/shapeTile(m), 1/detailTile(m), 1/weatherTile(m), erosion
    float4 u_extra2;                 // x = density source (0 hash, 1 noise textures), y = sun octaves (1 = single + powder),
                                     // z = fade end in m (0 = off), w = jitter frame (0 = fixed per pixel)
    float4 u_extra3;                 // rgb = ambient radiance at the layer top
    float4 u_extra4;                 // rgb = ambient radiance at the layer base
};

// ============================================================
// Noise / FBM
// ============================================================

// Interleaved-gradient hash 窶・fast, low-pattern-repetition.
#include "VolumetricCloud_NoiseTextures.hlsli"


struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

struct PSOutput
{
    float4 color : SV_TARGET0;  // SceneColor (alpha-blended cloud)
};

PSOutput PSMain(PSInput input)
{
    // Unpack CB params.
    float3 camPos    = u_worldData[0].xyz;
    float  sceneTime = u_worldData[0].w;
    float3 sunDir    = normalize(u_worldData[1].xyz);
    float  sunInt    = u_worldData[1].w;
    float3 sunColor  = u_worldData[2].rgb;
    float  cloudCover  = u_worldData[2].w;
    float  density   = u_worldData[3].x;
    float  windSpeed = u_worldData[3].y;
    float  baseAlt   = u_worldData[3].z;
    float  topAlt    = u_worldData[3].w;

    CloudMediaParams media;
    media.time           = sceneTime;
    media.cover          = cloudCover;
    media.density        = density;
    media.windSpeed      = windSpeed;
    media.baseAlt        = baseAlt;
    media.topAlt         = topAlt;
    media.invShapeTile   = u_extra1.x;
    media.invDetailTile  = u_extra1.y;
    media.invWeatherTile = u_extra1.z;
    media.erosion        = u_extra1.w;
    media.textureMode    = u_extra2.x > 0.5f;

    // Reconstruct world-space ray direction from screen UV.
    float2 ndcXY = float2(input.uv.x * 2.0f - 1.0f, 1.0f - input.uv.y * 2.0f);
    // Reverse-Z: near = 1.0, far = 0.0, so the NDC z literals used to reconstruct
    // the near/far world points are swapped relative to the forward-Z convention.
    float4 nearH = mul(float4(ndcXY, 1.0f, 1.0f), u_invVP);
    float4 farH  = mul(float4(ndcXY, 0.0f, 1.0f), u_invVP);
    if (abs(nearH.w) < 1e-7f || abs(farH.w) < 1e-7f)
    {
        PSOutput o; o.color = float4(0,0,0,0); return o;
    }
    float3 nearPt = nearH.xyz / nearH.w;
    float3 farPt  = farH.xyz  / farH.w;
    float3 rayDir = normalize(farPt - nearPt);

    // Don't render clouds below the horizon (downward rays skip the cloud slab).
    if (rayDir.y < -0.02f && camPos.y < baseAlt)
    {
        PSOutput o; o.color = float4(0,0,0,0); return o;
    }

    // Slab intersection.
    float2 tRange = SlabIntersect(camPos, rayDir, baseAlt, topAlt);
    if (tRange.x < 0.0f)
    {
        PSOutput o; o.color = float4(0,0,0,0); return o;
    }

    // Clamp march range to a reasonable maximum (100 km) to avoid artefacts.
    tRange.y = min(tRange.y, tRange.x + 100000.0f);

    // Distance fade (CL-1b / CL-2): grazing rays crossed up to 100 km of slab in 64 steps, so near the horizon
    // each step spanned ~1.5 km and the jitter showed as grain. The march now ends at fadeEnd (finer steps) and
    // the samples fade to the sky behind from fadeEnd / 2 on, a cheap stand-in for aerial perspective (by eye).
    const float fadeEnd = u_extra2.z;
    if (fadeEnd > 0.0f)
    {
        if (tRange.x >= fadeEnd)
        {
            PSOutput o; o.color = float4(0,0,0,0); return o;
        }
        tRange.y = min(tRange.y, fadeEnd);
    }

    // Primary march parameters.
    const int   kSteps    = 64;
    float       tSpan     = tRange.y - tRange.x;
    float       stepSize  = tSpan / float(kSteps);

    // Phase function setup.
    float cosTheta = dot(rayDir, sunDir);
    float phase    = lerp(PhaseHG(cosTheta, 0.6f),   // forward scatter
                          PhaseHG(cosTheta, -0.2f),  // back scatter
                          0.35f);

    // Multiple-scattering octaves (CL-1c): Wrenninge 2013 "Oz: The Great and Volumetric" / Hillaire 2016
    // (Frostbite): octave i scales the extinction toward the sun by a^i, the contribution by b^i and the phase
    // eccentricity by c^i, with a = b = c = 0.5. Octave 0 is the CL-1 single scattering (powder included).
    const uint octaves = clamp((uint)u_extra2.y, 1u, 4u);
    float octavePhase[4];
    octavePhase[0] = phase;
    [unroll] for (uint oi = 1; oi < 4; ++oi)
    {
        float k = exp2(-float(oi));
        octavePhase[oi] = lerp(PhaseHG(cosTheta, 0.6f * k), PhaseHG(cosTheta, -0.2f * k), 0.35f);
    }

    // Accumulation. alphaAccum = sum of the per-sample opacity seen through the cloud in front, which equals
    // 1 - transmit without the distance fade.
    float3 scatterAccum = float3(0,0,0);
    float  transmit     = 1.0f;
    float  alphaAccum   = 0.0f;

    // Texture mode starts each pixel's march at an interleaved-gradient offset (Jimenez 2014)
    // to break the step banding; hash mode keeps the old fixed half-step offset. A non-zero jitter frame
    // shifts the pixel by 5.588238 per frame (Jimenez 2014) so a temporal filter can average the offsets.
    float jitter = 0.5f;
    if (media.textureMode)
    {
        float2 pixel = input.position.xy + 5.588238f * u_extra2.w;
        jitter = frac(52.9829189f * frac(dot(pixel, float2(0.06711056f, 0.00583715f))));
    }

    for (int s = 0; s < kSteps; ++s)
    {
        float  t   = tRange.x + (float(s) + jitter) * stepSize;
        float3 pos = camPos + rayDir * t;

        float  d   = SampleCloudDensity(pos, media, true);
        if (d <= 0.0f) continue;

        // Extinction coefficient (density x absorption coefficient).
        float  sigma = CloudExtinction(d);    // 1/m, shared with the sun march
        float  sampleT = exp(-sigma * stepSize);
        float  sampleTau = 1.0f - sampleT;

        // Sun lighting: shadow march + HG phase + powder effect.
        float  sunT   = CloudSunTransmittance(pos, sunDir, media);
        // Powder darkening approximates multiple-scattering self-occlusion at
        // high density (dark edges, bright interior).
        float  powder = 1.0f - exp(-sigma * stepSize * 2.0f);
        float  sunScatter = sunT * phase * 2.0f * powder;
        for (uint o = 1; o < octaves; ++o)
        {
            float k = exp2(-float(o));
            sunScatter += k * octavePhase[o] * pow(sunT, k);
        }
        float  Li     = sunInt * sunScatter;

        // Ambient (CL-1c / CL-2): the ground-side radiance at the base, the sky-side one at the top.
        float  relH    = saturate((pos.y - baseAlt) / max(topAlt - baseAlt, 1.0f));
        float3 ambient = lerp(u_extra4.rgb, u_extra3.rgb, relH);

        float  fade = fadeEnd > 0.0f ? 1.0f - smoothstep(0.5f * fadeEnd, fadeEnd, t) : 1.0f;

        // Accumulate: integral of sigma_s L_i T dt (energy-conserving in-scattering).
        float  weight = transmit * sampleTau * fade;
        scatterAccum += weight * (sunColor * Li + ambient);
        alphaAccum   += weight;

        // Update transmittance.
        transmit *= sampleT;
        if (transmit < 0.005f) break;  // early termination
    }

    float alpha = fadeEnd > 0.0f ? alphaAccum : 1.0f - transmit;

    PSOutput o;
    o.color = float4(scatterAccum, alpha);
    return o;
}
