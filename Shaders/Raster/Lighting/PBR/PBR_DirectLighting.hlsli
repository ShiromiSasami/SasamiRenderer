#ifndef SASAMI_PBR_DIRECT_LIGHTING_HLSLI
#define SASAMI_PBR_DIRECT_LIGHTING_HLSLI

// Point/spot punctual-light accumulation, shared by the deferred
// (DeferredLighting_PS.hlsl) and forward (CookTorranceGGX_PS.hlsl) lighting
// passes. Both paths used to carry their own copy of this loop; keeping a
// single implementation prevents the two from silently drifting apart.
//
// Requires the including shader to have already declared/included, before
// this header:
//   - LightCB.hlsli               (u_lightCounts, u_debugParams, ...)
//   - StructuredBuffer<PointLight> u_pointLights;
//   - StructuredBuffer<SpotLight>  u_spotLights;
#include "Raster/Lighting/PBR/PBR_LightTypes.hlsli"
#include "Raster/Lighting/PBR/PBR_BRDF.hlsli"
#include "Raster/Lighting/PBR/PBR_Shadow.hlsli"
#include "Shared/Common/PunctualLightFalloff.hlsli"

// Cook-Torrance surface parameters needed to evaluate the punctual-light BRDF.
// Filled out identically by the deferred and forward lighting passes.
struct PbrSurface
{
    float3 worldPos;
    float3 N;
    float3 V;
    float3 diffuseReflectance;
    float3 F0;
    float  roughness;
    float  a;   // roughness^2 (GGX alpha)
    float  NdotV;
    float  ao;
    float3 specularEnergyCompensation; // SpecularEnergyCompensation(F0, NdotV, roughness)
    // Forward Subsurface only (P11 11d): Burley d per colour (m) and the curvature radius (m) for
    // PreintegratedSkinDiffuse. 0 keeps the plain N.L diffuse (the deferred path blurs on screen instead).
    float3 subsurfaceD;
    float  curvatureRadius;
    // ClearCoat (P9 9a): coat strength (0 = no coat) and perceptual roughness, for SurfaceLayers.
    float  clearCoat;
    float  clearCoatRoughness;
    // Sheen (P9 9b): sheen colour (0 = no sheen), its perceptual roughness and SheenBaseScaling, for SurfaceLayers.
    float3 sheenColor;
    float  sheenRoughness;
    float  sheenScaling;
    // Anisotropic (P9 9c): strength (0 = isotropic GGX) and the unit direction orthogonal to N.
    float  anisotropy;
    float3 anisotropyT;
    // Iridescence (P9 9e): strength (0 = Schlick only) and IridescenceFresnel at N.V, which replaces F for every light.
    float  iridescence;
    float3 iridescenceF;
};

// Specular and diffuse Fresnel of a punctual light at V.H, with the thin film blended in (Sample Viewer's
// BRDF_specularGGXIridescence / BRDF_lambertianIridescence). iridescence 0 is FresnelSchlick.
float3 SurfaceSpecularFresnel(PbrSurface s, float VdotH)
{
    return lerp(FresnelSchlick(VdotH, s.F0), s.iridescenceF, s.iridescence);
}
float3 SurfaceDiffuseFresnel(PbrSurface s, float VdotH)
{
    return IridescenceDiffuseFresnel(FresnelSchlick(VdotH, s.F0), s.iridescenceF, s.iridescence);
}

// D x V of a punctual light's specular direction: the anisotropic lobe when the surface has one, else isotropic GGX.
float PunctualSpecularDV(PbrSurface s, float3 Lr, float3 Hr, float NdotLr, float NdotHr)
{
    if (s.anisotropy > 0.0) {
        return AnisotropicSpecularDV(s.N, s.anisotropyT, s.V, Lr, Hr, s.NdotV, NdotLr, NdotHr, s.roughness, s.anisotropy);
    }
    return DistributionGGX(NdotHr, s.a) * V_SmithGGXCorrelated(s.NdotV, NdotLr, s.roughness);
}

// ClearCoatOverBase / SheenOverBase (PBR_BRDF.hlsli) for a point / spot light. The layers share the shading normal and
// take the light's centre direction (no sphere-light widening). A material has at most one of them. NdotL is before
// the micro-shadow, which scales only the layer's own term (the sheen's visibility needs the unshadowed N.L).
float3 SurfaceLayers(PbrSurface s, float3 L, float3 base, float NdotL, float microShadow)
{
    if (s.clearCoat <= 0.0 && !any(s.sheenColor > 0.0)) {
        return base;
    }
    float3 H = normalize(s.V + L);
    float NdotH = saturate(dot(s.N, H));
    base = ClearCoatOverBase(base, NdotH, saturate(dot(L, H)), NdotL * microShadow, s.clearCoat, s.clearCoatRoughness);
    return SheenOverBase(base, NdotH, s.NdotV, NdotL, s.sheenColor * microShadow, s.sheenRoughness, s.sheenScaling);
}

// Diffuse cosine term with its micro-shadow, or the pre-integrated skin term (no micro-shadow: it would
// cut the light wrapped past N.L = 0) when the surface carries a subsurface d.
float3 PunctualDiffuseCosine(PbrSurface s, float3 L, float microShadow)
{
    if (any(s.subsurfaceD > 0.0)) {
        return PreintegratedSkinDiffuse(dot(s.N, L), s.subsurfaceD, s.curvatureRadius);
    }
    return saturate(dot(s.N, L)) * microShadow;
}

// Sphere light specular, Karis 2013 ("Real Shading in Unreal Engine 4", sphere lights): the
// representative point is the point of the sphere closest to the mirror ray, and the GGX lobe keeps
// its energy by the normalization ratio (alpha / alpha')^2, alpha' = saturate(alpha + radius / (3 dist)).
// Returns the specular light direction and the D scale; radius <= 0 returns L and 1 (punctual).
// The diffuse stays on the centre direction: a sphere above the horizon has a point light's irradiance.
float3 SphereLightSpecularDir(float3 toL, float dist, float3 L, float3 N, float3 V, float radius, float a,
                              out float dScale)
{
    dScale = 1.0;
    if (radius <= 0.0) {
        return L;
    }
    float3 r = reflect(-V, N);
    float3 centerToRay = dot(toL, r) * r - toL;
    float3 closest = toL + centerToRay * saturate(radius / max(length(centerToRay), 1e-5));
    float alpha = max(a, MIN_GGX_ALPHA);
    float alphaWide = saturate(alpha + radius / (3.0 * dist));
    dScale = (alpha / alphaWide) * (alpha / alphaWide);
    // Inside the sphere with the centre perpendicular to the mirror ray, closest is the shading point itself.
    float closestLen = length(closest);
    return closestLen > 1e-5 ? closest / closestLen : L;
}

// IES profile (task 20261030-todo045 P10; LightSystem::LoadIesProfile, IesProfile.h): per slot a
// IES_VERTICAL x IES_HORIZONTAL grid of candela / peak candela, [h * IES_VERTICAL + v], vertical 0..180 deg
// from the photometric axis (0 = nadir), horizontal 0..360 deg from `tangent` toward cross(axis, tangent).
// slot 0 = no profile. Only shaders that bind u_iesProfiles define PBR_IES_PROFILES (DX12 deferred);
// elsewhere the profile is ignored (scale 1).
static const uint IES_VERTICAL = 64;
static const uint IES_HORIZONTAL = 32;
float IesProfileScale(uint slot, float3 lightToSurface, float3 axis, float3 tangent)
{
#ifdef PBR_IES_PROFILES
    if (slot == 0) {
        return 1.0;
    }
    const float pi = 3.14159265;
    float theta = acos(clamp(dot(lightToSurface, axis), -1.0, 1.0));
    float3 bitangent = cross(axis, tangent);
    float phi = atan2(dot(lightToSurface, bitangent), dot(lightToSurface, tangent));
    phi = phi < 0.0 ? phi + 2.0 * pi : phi;
    float vPos = theta / pi * (IES_VERTICAL - 1);
    uint v0 = min((uint)vPos, IES_VERTICAL - 2);
    float fv = saturate(vPos - v0);
    float hPos = phi / (2.0 * pi) * IES_HORIZONTAL;
    uint h0 = ((uint)hPos) % IES_HORIZONTAL;
    uint h1 = (h0 + 1) % IES_HORIZONTAL;
    float fh = saturate(hPos - floor(hPos));
    uint base = (slot - 1) * IES_VERTICAL * IES_HORIZONTAL;
    float a = lerp(u_iesProfiles[base + h0 * IES_VERTICAL + v0], u_iesProfiles[base + h0 * IES_VERTICAL + v0 + 1], fv);
    float b = lerp(u_iesProfiles[base + h1 * IES_VERTICAL + v0], u_iesProfiles[base + h1 * IES_VERTICAL + v0 + 1], fv);
    return lerp(a, b, fh);
#else
    return 1.0;
#endif
}

// One point light. rasterShadows = false skips the shadow map and the contact shadow: the
// SWRT ReSTIR path (DeferredLighting_PS) already multiplied its weight by a traced shadow ray.
// params.y > 0 makes it a sphere light for the specular (SphereLightSpecularDir).
// params.z > 0 is an IES slot; a point light's photometric axis is world down with horizontal 0 deg along +X.
float3 EvalPointLight(PbrSurface s, int li, float aoDirectStrength, bool rasterShadows)
{
    PointLight pl = u_pointLights[li];
    float3 toL = pl.posRange.xyz - s.worldPos;
    float dist = length(toL);
    if (dist < pl.posRange.w && dist > 1e-4 && pl.colorIntensity.w > 0.0) {
        float3 Lp = toL / dist;
        float atten = PunctualLightFalloff(dist, pl.posRange.w, (uint)u_debugParams.z)
                    * IesProfileScale((uint)pl.params.z, -Lp, float3(0.0, -1.0, 0.0), float3(1.0, 0.0, 0.0));
        float3 Hp = normalize(s.V + Lp);
        float NdotLp = saturate(dot(s.N, Lp));
        float VdotHp = saturate(dot(s.V, Hp));
        float dScale;
        float3 Lr = SphereLightSpecularDir(toL, dist, Lp, s.N, s.V, pl.params.y, s.a, dScale);
        float3 Hr = normalize(s.V + Lr);
        float NdotLr = saturate(dot(s.N, Lr));
        float NdotHr = saturate(dot(s.N, Hr));
        float VdotHr = saturate(dot(s.V, Hr));
        float3 Fp = SurfaceSpecularFresnel(s, VdotHr);
        float3 specP = (PunctualSpecularDV(s, Lr, Hr, NdotLr, NdotHr) * dScale) * Fp * s.specularEnergyCompensation;
        float3 diffP = (1.0 - SurfaceDiffuseFresnel(s, VdotHp)) * s.diffuseReflectance / 3.14159265
                     * DiffuseLobeScale(s.NdotV, NdotLp, VdotHp, s.roughness, (int)(u_lightCounts.w + 0.5));
        // Per-light occlusion: screen-space contact shadow toward the light
        // (UE contact shadows / Filament punctual lights) + micro-shadowing.
        float microP = ComputeMicroShadowing(NdotLp, s.ao, aoDirectStrength);
        float shadowP = 1.0;
        int pointShadowIndex = (int)pl.params.x;
        if (rasterShadows && pointShadowIndex >= 0) {
            shadowP *= SamplePointShadow(s.worldPos, s.N, pl.posRange.xyz, pointShadowIndex);
        }
        if (rasterShadows && NdotLp > 0.0) {
            shadowP *= ComputePunctualContactShadow(s.worldPos, s.N, Lp, dist);
        }
        return SurfaceLayers(s, Lp, diffP * PunctualDiffuseCosine(s, Lp, microP) + specP * NdotLr * microP, NdotLp, microP)
             * pl.colorIntensity.rgb * pl.colorIntensity.w * atten * shadowP;
    }
    return 0.0;
}

// One spot light (cone attenuation + shadow map); rasterShadows as in EvalPointLight.
// params.z > 0 makes it a sphere light for the specular like a point light; the cone and the
// shadow stay on the centre direction.
// params.w = 8 * IES slot + yaw (radians, [0, 2pi)): the profile's axis is the spot direction and its
// horizontal 0 deg the yaw's right vector (cos yaw, 0, -sin yaw), which stays perpendicular at any pitch.
float3 EvalSpotLight(PbrSurface s, int li, float aoDirectStrength, bool rasterShadows)
{
    SpotLight sl = u_spotLights[li];
    float3 toL = sl.posRange.xyz - s.worldPos;
    float dist = length(toL);
    if (dist < sl.posRange.w && dist > 1e-4 && sl.colorIntensity.w > 0.0) {
        float3 Ls = toL / dist;
        float3 spotDir = normalize(sl.dirCosInner.xyz);
        float cosTheta = dot(normalize(-Ls), spotDir);
        float spot = smoothstep(sl.params.x, sl.dirCosInner.w, cosTheta);
        uint iesSlot = (uint)(sl.params.w / 8.0);
        float iesYaw = sl.params.w - 8.0 * iesSlot;
        float atten = PunctualLightFalloff(dist, sl.posRange.w, (uint)u_debugParams.z)
                    * IesProfileScale(iesSlot, -Ls, spotDir, float3(cos(iesYaw), 0.0, -sin(iesYaw)));
        float3 Hs = normalize(s.V + Ls);
        float NdotLs = saturate(dot(s.N, Ls));
        float VdotHs = saturate(dot(s.V, Hs));
        float dScale;
        float3 Lr = SphereLightSpecularDir(toL, dist, Ls, s.N, s.V, sl.params.z, s.a, dScale);
        float3 Hr = normalize(s.V + Lr);
        float NdotLr = saturate(dot(s.N, Lr));
        float NdotHr = saturate(dot(s.N, Hr));
        float VdotHr = saturate(dot(s.V, Hr));
        float3 Fs = SurfaceSpecularFresnel(s, VdotHr);
        float3 specS = (PunctualSpecularDV(s, Lr, Hr, NdotLr, NdotHr) * dScale) * Fs * s.specularEnergyCompensation;
        float3 diffS = (1.0 - SurfaceDiffuseFresnel(s, VdotHs)) * s.diffuseReflectance / 3.14159265
                     * DiffuseLobeScale(s.NdotV, NdotLs, VdotHs, s.roughness, (int)(u_lightCounts.w + 0.5));

        // Spot shadow: 3x3 PCF, per-light shadow slice from params.y
        float spotShadow = rasterShadows ? SampleSpotShadow(s.worldPos, s.N, dist, (int)sl.params.y) : 1.0;

        float3 spotColor = sl.colorIntensity.rgb * sl.colorIntensity.w * atten * spot * spotShadow;
        float microS = ComputeMicroShadowing(NdotLs, s.ao, aoDirectStrength);
        if (rasterShadows && NdotLs > 0.0) {
            spotColor *= ComputePunctualContactShadow(s.worldPos, s.N, Ls, dist);
        }
        return SurfaceLayers(s, Ls, diffS * PunctualDiffuseCosine(s, Ls, microS) + specS * NdotLr * microS, NdotLs, microS)
             * spotColor;
    }
    return 0.0;
}

// Accumulates the point lights from firstLight on (0 = all). Identical math in the
// deferred and forward paths. DeferredLighting_PS passes the ReSTIR light count to
// shade only the lights the SWRT ReSTIR pass did not cover.
float3 AccumulatePointLights(PbrSurface s, float aoDirectStrength, int firstLight = 0)
{
    float3 Lo = 0.0;
    int pointCount = (int)u_lightCounts.x;
    for (int li = firstLight; li < pointCount; ++li) {
        Lo += EvalPointLight(s, li, aoDirectStrength, true);
    }
    return Lo;
}

// Accumulates the spot lights from firstLight on (0 = all); see AccumulatePointLights.
float3 AccumulateSpotLights(PbrSurface s, float aoDirectStrength, int firstLight = 0)
{
    float3 Lo = 0.0;
    int spotCount = (int)u_lightCounts.y;
    for (int li = firstLight; li < spotCount; ++li) {
        Lo += EvalSpotLight(s, li, aoDirectStrength, true);
    }
    return Lo;
}

#endif // SASAMI_PBR_DIRECT_LIGHTING_HLSLI
