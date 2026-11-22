// OceanSurface_PS.hlsl
// Forward shading of the CPU ocean mesh (OceanSurfaceRenderPass), drawn over the lit opaque scene and the sky.
//   - Reflection: the skybox cubemap the Skybox pass draws (the analytic ProceduralSky.hlsli colour when none
//     is bound) in the reflected direction, weighted by Schlick's Fresnel with F0 = 0.02 (water, IOR 1.33).
//   - Sun glint: GGX microfacet specular (Walter et al. 2007) with Schlick-GGX visibility, in HDR so bloom
//     turns the brightest facets into sparkles.
//   - Transmission: the scene behind the water (TransmissionSceneColor snapshot), offset by the normal,
//     attenuated by Beer-Lambert absorption along an approximate in-water path (vertical depth / cos(view)),
//     with the absorbed part replaced by in-scattered deep-water colour lit by the sun.
//   - Crest back-light: a forward-scattering lobe on high crests when looking towards the sun, an ad hoc
//     approximation of light passing through thin wave tops (no paper; common in game ocean shading).
//   - Foam: diffuse, nearly opaque white lit by the sun and the sky, from the per-vertex foam amount.
//   - Ripples: a tiling slope field (dh/dx, dh/dz) of short wind waves, computed on the CPU by FFT
//     (Tessendorf 2001), tilts the mesh normal per pixel. A second, rotated and scaled tap hides the tiling.
//     Where a tap's texels get smaller than the pixel footprint it fades out and its slope variance moves
//     into the glint roughness instead (Bruneton, Neyret & Holzschuch 2010), so far water does not shimmer.
//   - Caustics are not drawn here since 4e-2: DeferredLighting_PS applies them to the sun's direct light at
//     every receiver under the water (WaterCaustics.hlsli), so they follow shadows and the receiver's own
//     position.
//   - From below (4g-2, world[2].x = 1): a camera under the water sees the underside. The view ray is refracted
//     out of the water (Snell, 1.33 -> 1) into the sky inside Snell's window (critical angle asin(1/1.33) =
//     48.8 deg from the normal) and totally reflected outside it. The weights are the exact unpolarised
//     dielectric Fresnel of the water-to-air interface (Schlick does not know about total internal reflection).
//     The reflected ray would show the water below; deep-water in-scatter stands in for it. The refracted ray
//     reads the sky cubemap only, so above-water geometry (rock tops) is missing from the window.
//     UnderwaterRenderPass fogs the result by distance afterwards.
// Inputs packed by the owner into the vertex colour: r = foam, g = water depth (m), b = crest height (m).

#include "Effects/Sky/ProceduralSky/ProceduralSky.hlsli"

// Mirrors OceanSurface_VS.hlsl's CameraCB (b0); layout documented in OceanSurfaceRenderPass.cpp.
cbuffer CameraCB : register(b0)
{
    row_major float4x4 viewProj;
    row_major float4x4 world;   // ripple params, not a matrix: [0] = active, patch, strength, slope variance;
                                // [1] = second-tap scale, second-tap weight, field resolution
                                // [2] = x underside mode (1 = Snell's window, 0 = shade as from above)
    float4 extra0;   // xyz camera position, w skybox cubemap bound
    float4 extra1;   // xyz sun direction (light to surface), w sun intensity
    float4 extra2;   // rgb sun colour, w glint roughness
    float4 extra3;   // x backdrop bound, y refraction strength, zw viewport size
    float4 extra4;   // rgb absorption (1/m), w foam brightness
    float4 extra5;   // rgb deep-water scatter colour, w crest back-light strength
    float4 extra6;   // rgb foam colour, w shore fade depth (m)
};

Texture2D BackdropTex : register(t1);
TextureCube SkyTex : register(t2);
SamplerState BackdropSampler : register(s0);   // linear clamp; also fine for the cubemap
StructuredBuffer<float2> RippleSlopes : register(t3);   // res^2 slopes, row-major in z, tiles every patch metres
#define OCEAN_RIPPLE_BUFFER RippleSlopes
#include "Fluid/OceanRippleSampling.hlsli"

float3 SkyRadiance(float3 dir, float3 toLight)
{
    if (extra0.w > 0.5f) {
        return SkyTex.SampleLevel(BackdropSampler, dir, 0).rgb;
    }
    return ComputeSkyColor(dir, toLight, extra2.rgb, extra1.w);
}

struct PSInput
{
    float4 svPosition  : SV_POSITION;
    float3 worldPos    : TEXCOORD0;
    float3 worldNormal : TEXCOORD1;
    float3 shading     : TEXCOORD2;   // foam, depth, crest height
};

static const float kWaterF0 = 0.02f;
// Longest in-water path the absorption sees; beyond it the water is opaque at any sane absorption anyway.
static const float kMaxPath = 40.0f;

float GgxDistribution(float NdotH, float alpha)
{
    const float a2 = alpha * alpha;
    const float d = NdotH * NdotH * (a2 - 1.0f) + 1.0f;
    return a2 / (PI * d * d);
}

float SchlickGgxVisibility(float NdotV, float NdotL, float alpha)
{
    // Schlick-GGX G with k = alpha / 2, divided by 4 N.L N.V.
    const float k = alpha * 0.5f;
    const float gv = NdotV / (NdotV * (1.0f - k) + k);
    const float gl = NdotL / (NdotL * (1.0f - k) + k);
    return gv * gl / max(4.0f * NdotV * NdotL, 1e-4f);
}

// Unpolarised Fresnel reflectance for light arriving at cosI from the medium with index etaI into etaT;
// 1 past the critical angle (total internal reflection).
float FresnelDielectric(float cosI, float etaI, float etaT)
{
    const float sin2T = (etaI / etaT) * (etaI / etaT) * saturate(1.0f - cosI * cosI);
    if (sin2T >= 1.0f) {
        return 1.0f;
    }
    const float cosT = sqrt(1.0f - sin2T);
    const float rs = (etaI * cosI - etaT * cosT) / (etaI * cosI + etaT * cosT);
    const float rp = (etaT * cosI - etaI * cosT) / (etaT * cosI + etaI * cosT);
    return 0.5f * (rs * rs + rp * rp);
}

float4 PSMain(PSInput input) : SV_Target0
{
    // Derivatives before any branch on per-pixel data.
    const float footprint = max(length(ddx(input.worldPos.xz)), length(ddy(input.worldPos.xz)));
    const float foam = saturate(input.shading.x);
    const float depth = max(input.shading.y, 0.0f);
    const float crest = input.shading.z;

    float3 n = normalize(input.worldNormal);
    float lostVariance = 0.0f;
    if (world[0].x > 0.5f) {
        const float patch = world[0].y;
        const float strength = world[0].z;
        const float variance = world[0].w;
        const float patch2 = patch * world[1].x;
        const float w2 = world[1].y;
        const float w1 = 1.0f - w2;
        const uint res = (uint)world[1].z;
        const float fade1 = RippleFade(patch / (float)res, footprint);
        const float fade2 = RippleFade(patch2 / (float)res, footprint);
        const float2 s1 = SampleRippleSlope(input.worldPos.xz, patch, res);
        // Second tap in a frame rotated by 0.61 rad; its slope is rotated back.
        const float c = cos(kRippleSecondAngle);
        const float sn = sin(kRippleSecondAngle);
        const float2 xz = input.worldPos.xz;
        const float2 rotated = float2(c * xz.x - sn * xz.y, sn * xz.x + c * xz.y);
        const float2 r2 = SampleRippleSlope(rotated, patch2, res);
        const float2 s2 = float2(c * r2.x + sn * r2.y, -sn * r2.x + c * r2.y);
        // Dry sand gets no ripples.
        const float wet = saturate(depth / 0.3f);
        const float2 slope = strength * wet * (w1 * fade1 * s1 + w2 * fade2 * s2);
        // Taps treated as independent: the variance they no longer resolve goes to the GGX alpha.
        lostVariance = strength * strength * wet * variance *
                       (w1 * w1 * (1.0f - fade1 * fade1) + w2 * w2 * (1.0f - fade2 * fade2));
        // Height-slope addition in the mesh normal's frame (approximate for tilted mesh normals).
        n = normalize(float3(n.x - slope.x * n.y, n.y, n.z - slope.y * n.y));

    }
    const float3 viewDir = normalize(extra0.xyz - input.worldPos);
    const float3 lightDir = normalize(extra1.xyz);
    const float3 toLight = -lightDir;
    const float3 sunRadiance = extra2.rgb * extra1.w;
    // The mesh is drawn without culling. Its normal points out of the water, so a face turned away from the
    // camera is the underside seen from below.
    if (dot(n, viewDir) < 0.0f) {
        if (world[2].x > 0.5f) {
            const float3 skyAmbientBelow = SkyRadiance(float3(0.0f, 1.0f, 0.0f), toLight);
            // Viewer side normal (into the water), incident cosine on the water side.
            const float3 nWater = -n;
            const float cosI = saturate(dot(viewDir, nWater));
            const float reflectance = FresnelDielectric(cosI, 1.33f, 1.0f);
            const float3 outDir = refract(-viewDir, nWater, 1.33f);
            float3 window = 0.0f.xxx;
            if (reflectance < 1.0f) {
                float3 airDir = normalize(outDir);
                airDir.y = max(airDir.y, 0.0f);
                window = SkyRadiance(normalize(airDir + float3(0.0f, 1e-4f, 0.0f)), toLight);
            }
            const float3 deepWater = extra5.rgb * (sunRadiance * 0.5f + skyAmbientBelow * 0.5f);
            float3 below = lerp(window, deepWater, reflectance);
            if (foam > 0.0f) {
                // Foam seen from below: light that came through it, dimmer than from above.
                const float3 foamBelow = extra6.rgb * extra4.w * (sunRadiance / PI + skyAmbientBelow * 0.3f) * 0.4f;
                below = lerp(below, foamBelow, foam);
            }
            return float4(below, 1.0f);
        }
        n = -n;
    }
    const float roughness = max(extra2.w, 0.02f);
    // GGX alpha^2 ~ mean(sx^2 + sz^2) of the microfacet slopes, so unresolved ripple variance adds to it.
    const float alpha = sqrt(roughness * roughness * roughness * roughness + lostVariance);

    const float NdotV = saturate(dot(n, viewDir));
    const float NdotL = saturate(dot(n, toLight));
    const float fresnel = kWaterF0 + (1.0f - kWaterF0) * pow(1.0f - NdotV, 5.0f);

    // Reflection. A reflected ray that points below the horizon would hit other waves; folding it up keeps it
    // on the sky instead of the sky shader's dark ground colour.
    float3 reflectDir = reflect(-viewDir, n);
    reflectDir.y = abs(reflectDir.y);
    const float3 skyReflection = SkyRadiance(reflectDir, toLight);

    const float3 h = normalize(viewDir + toLight);
    const float NdotH = saturate(dot(n, h));
    const float VdotH = saturate(dot(viewDir, h));
    const float glintFresnel = kWaterF0 + (1.0f - kWaterF0) * pow(1.0f - VdotH, 5.0f);
    const float3 glint = GgxDistribution(NdotH, alpha) * SchlickGgxVisibility(max(NdotV, 1e-3f), NdotL, alpha)
                       * glintFresnel * NdotL * sunRadiance;

    // Transmission along the view ray down to the bed: vertical depth over the cosine of the view angle.
    const float viewCos = max(abs(viewDir.y), 0.08f);
    const float path = min(depth / viewCos, kMaxPath);
    const float3 transmittance = exp(-extra4.rgb * path);
    // One zenith sample stands in for the sky hemisphere average.
    const float3 skyAmbient = SkyRadiance(float3(0.0f, 1.0f, 0.0f), toLight);
    const float3 inScatter = extra5.rgb * (sunRadiance * 0.5f + skyAmbient * 0.5f) * (1.0f - transmittance);

    float3 backdrop = 0.0f.xxx;
    float3 backdropStraight = 0.0f.xxx;
    const bool hasBackdrop = extra3.x > 0.5f;
    if (hasBackdrop) {
        const float2 screenUv = input.svPosition.xy / max(extra3.zw, 1.0f.xx);
        // Thin water bends little: scale the offset by depth so the shoreline does not pull in sand from
        // farther up the beach.
        const float2 offset = n.xz * extra3.y * saturate(depth);
        backdrop = BackdropTex.SampleLevel(BackdropSampler, screenUv + offset, 0).rgb;
        backdropStraight = BackdropTex.SampleLevel(BackdropSampler, screenUv, 0).rgb;
    }
    const float3 transmitted = backdrop * transmittance + inScatter;

    // Crest back-light: looking towards the sun through the top of a wave.
    const float towardsSun = pow(saturate(dot(viewDir, lightDir)), 4.0f);
    const float3 crestLight = extra5.rgb * 6.0f * extra5.w * towardsSun * saturate(crest) * sunRadiance;

    float3 color = lerp(transmitted + crestLight, skyReflection, fresnel) + glint;

    // Shore: water thinner than the fade depth blends into the unrefracted backdrop, so the waterline has no
    // hard edge against the sand.
    if (hasBackdrop && extra6.w > 0.0f) {
        color = lerp(backdropStraight, color, saturate(depth / extra6.w));
    }

    // Foam is a diffuse scattering layer on top: it hides both the reflection and the glint beneath it.
    if (foam > 0.0f) {
        const float3 foamLit = extra6.rgb * extra4.w * (sunRadiance * (0.35f + 0.65f * NdotL) / PI + skyAmbient * 0.3f);
        color = lerp(color, foamLit, foam);
    }
    return float4(color, 1.0f);
}
