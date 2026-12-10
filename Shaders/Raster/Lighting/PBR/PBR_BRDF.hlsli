#ifndef SASAMI_PBR_BRDF_HLSLI
#define SASAMI_PBR_BRDF_HLSLI

#include "RayTracing/GI/GI_ProbeVisibility.hlsli" // octahedral map for the anisotropy direction

// --- PBR helpers (Cook-Torrance microfacet model) ---
// D_GGX(N,H,alpha) = alpha^2 / (PI * ((N.H)^2 * (alpha^2 - 1) + 1)^2)
// alpha is floored at 0.045^2 (Filament's MIN_PERCEPTUAL_ROUGHNESS for fp32) instead of clamping
// the denominator: d >= a2 > 0 on [0,1], so the floor alone keeps it finite. A denominator clamp
// of 1e-4 flattened the peak of every lobe below roughness ~0.27 (r=0.2: 199 -> 16).
static const float MIN_GGX_ALPHA = 0.002025;

float DistributionGGX(float NdotH, float a)
{
    a = max(a, MIN_GGX_ALPHA);
    float a2 = a * a;
    float d  = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / (3.14159265 * d * d);
}

// Schlick-GGX geometry approximation:
// G1(v) = (N.V) / ((N.V) * (1 - k) + k)
float GeometrySchlickGGX(float NdotV, float k)
{
    return NdotV / max(NdotV * (1.0 - k) + k, 1e-4);
}

// Smith masking-shadowing for both view/light:
// G_Smith = G1(N.V) * G1(N.L)
float GeometrySmith(float NdotV, float NdotL, float k)
{
    return GeometrySchlickGGX(NdotV, k) * GeometrySchlickGGX(NdotL, k);
}

// Height-correlated Smith visibility, V = G / (4 N.V N.L): the specular BRDF is then D * V * F.
// Heitz 2014, "Understanding the Masking-Shadowing Function in Microfacet-Based BRDFs";
// Karis 2014 / Filament (V_SmithGGXCorrelated). Takes perceptual roughness; alpha uses the same
// floor as DistributionGGX so alpha^2 stays consistent with D.
float V_SmithGGXCorrelated(float NdotV, float NdotL, float roughness)
{
    float a = max(roughness * roughness, MIN_GGX_ALPHA);
    float a2 = a * a;
    float lambdaV = NdotL * sqrt(max(NdotV * NdotV * (1.0 - a2) + a2, 1e-5));
    float lambdaL = NdotV * sqrt(max(NdotL * NdotL * (1.0 - a2) + a2, 1e-5));
    return 0.5 / max(lambdaV + lambdaL, 1e-5);
}

// Schlick Fresnel approximation:
// F(cosTheta) = F0 + (1 - F0) * (1 - cosTheta)^5
float3 FresnelSchlick(float cosTheta, float3 F0)
{
    return F0 + (1.0 - F0) * pow(1.0 - cosTheta, 5.0);
}

// --- Approximate direct-light BRDF terms (BRDF-1, `render.brdf`; LightCB u_lightCounts.w) ---
// Mode bits: 1 = approximate visibility, 2 = approximate Fresnel. 0 keeps the exact terms above.
static const int BRDF_APPROX_VISIBILITY = 1;
static const int BRDF_APPROX_FRESNEL = 2;

// Height-correlated Smith without the square roots: the joint approximation of Karis (UE4
// Vis_SmithJointApprox, after Heitz 2014) = Hammon 2017 / Filament V_SmithGGXCorrelatedFast.
// lambdaV ~ N.L (N.V (1 - a) + a), with a = alpha (not alpha^2).
float V_SmithGGXCorrelatedApprox(float NdotV, float NdotL, float roughness)
{
    float a = max(roughness * roughness, MIN_GGX_ALPHA);
    float visV = NdotL * (NdotV * (1.0 - a) + a);
    float visL = NdotV * (NdotL * (1.0 - a) + a);
    return 0.5 / max(visV + visL, 1e-5);
}

// Schlick's (1 - cosTheta)^5 replaced by a spherical Gaussian, Karis 2013 ("Real Shading in
// Unreal Engine 4", SIGGRAPH course notes): 2^((-5.55473 c - 6.98316) c).
float3 FresnelSchlickSphericalGaussian(float cosTheta, float3 F0)
{
    return F0 + (1.0 - F0) * exp2((-5.55473 * cosTheta - 6.98316) * cosTheta);
}

float DirectVisibilityTerm(float NdotV, float NdotL, float roughness, int approxMode)
{
    return (approxMode & BRDF_APPROX_VISIBILITY) != 0 ? V_SmithGGXCorrelatedApprox(NdotV, NdotL, roughness)
                                                      : V_SmithGGXCorrelated(NdotV, NdotL, roughness);
}

float3 DirectFresnelTerm(float VdotH, float3 F0, int approxMode)
{
    return (approxMode & BRDF_APPROX_FRESNEL) != 0 ? FresnelSchlickSphericalGaussian(VdotH, F0)
                                                   : FresnelSchlick(VdotH, F0);
}

// Diffuse lobe (`render.diffuse`, LightCB u_lightCounts.w bit 64; task 20261030-todo045 P10).
// Bit off = Lambert. Bit on = Burley 2012 ("Physically-Based Shading at Disney") retro-reflection with
// the perceptual roughness, as UE4's Diffuse_Burley. Returns the factor on Lambert's albedo / PI, so
// callers keep their (1 - F) energy split and get exactly 1 for Lambert. LdotH equals VdotH.
static const int BRDF_DIFFUSE_BURLEY = 64;

float DiffuseLobeScale(float NdotV, float NdotL, float LdotH, float roughness, int brdfBits)
{
    if ((brdfBits & BRDF_DIFFUSE_BURLEY) == 0) {
        return 1.0;
    }
    float fd90 = 0.5 + 2.0 * roughness * LdotH * LdotH;
    float lightScatter = 1.0 + (fd90 - 1.0) * pow(1.0 - NdotL, 5.0);
    float viewScatter = 1.0 + (fd90 - 1.0) * pow(1.0 - NdotV, 5.0);
    return lightScatter * viewScatter;
}

// Specular occlusion approximation for image-based specular term.
// One practical form used in real-time renderers:
// SO = saturate((N.V + AO)^(2^(-16*roughness - 1)) - 1 + AO)
// How much of this pixel's indirect specular the reflection composite pass will supply.
//
// The composite (SWRT_ReflectionComposite_PS.hlsl / the SSR composite share one PSO) adds its
// contribution on top of SceneColor with an additive blend. The lighting pass had already put a
// full-strength EvaluateSpecularIbl there, so the same indirect specular was counted twice on
// every reflective surface. The lighting pass now fades its IBL specular out by this coverage,
// which makes the total IBL*(1-c) + traced*c: no double count, and misses (alpha 0) still keep
// their IBL specular instead of going black.
//
// Both sides MUST derive the coverage from this one function. If the lighting pass and the
// composite disagree even slightly, the difference shows up as a brightness seam exactly along
// the edge of the traced reflection.
// Mirrors SurfaceMaterial::EncodeShadingSelector (Source/Renderer/Scene/SurfaceMaterial.h).
// The selector arrives either straight from the material CB or via GBufferSpecularWorkflow.a,
// which is R8G8B8A8_UNORM -- so 0.5 comes back as ~0.502 and an equality test would miss it.
// Compare against the midpoints instead.
//   0.0 = Standard / metallic-roughness, 0.5 = Toon, 1.0 = Standard / specular-glossiness
//   0.125 / 0.875 = StylizedPbr with metallic-roughness / specular-glossiness inputs
//   0.03125 = Subsurface (metallic-roughness; .rgb holds the scattering radius)
//   0.05 = ClearCoat (metallic-roughness; .r coat strength, .g coat roughness)
//   0.078125 = Sheen (metallic-roughness; .rg sheen colour packed by DecodeSheenColor, .b sheen roughness)
//   0.21875 = Anisotropic (metallic-roughness; .r strength; material CB .g rotation / pi, GBuffer .gb the
//             octahedral world-space direction, see EncodeAnisotropyDirection)
//   0.0078125 = Iridescence (metallic-roughness; .r strength, .g film thickness / 1000 nm, .b (film IOR - 1) / 2)
bool IsToonShading(float selector)              { return selector > 0.25 && selector < 0.75; }
// Subsurface: 0.03125 -> 8/255 ~0.0314 through UNORM8. Shaded as Standard except that the deferred
// lighting pass splits its diffuse out for SubsurfaceBlur_PS.
bool IsSubsurfaceShading(float selector)        { return selector > 0.015625 && selector < 0.04; }
// ClearCoat: 0.05 -> 13/255 ~0.051 through UNORM8.
bool IsClearCoatShading(float selector)         { return selector > 0.04 && selector < 0.0625; }

// Clear coat layer (ShadingModel::ClearCoat, task 20261030-todo045 P9 9a), Filament's clearCoatLobe: an
// isotropic GGX lobe with F0 0.04 (IOR 1.5), Kelemen 2001 visibility 0.25 / (L.H)^2 and Schlick Fresnel
// scaled by the coat strength. Fc is what the coat reflects; the caller scales the base layer by (1 - Fc).
float ClearCoatSpecular(float NdotH, float LdotH, float strength, float coatRoughness, out float Fc)
{
    Fc = FresnelSchlick(LdotH, 0.04).x * strength;
    float Vc = saturate(0.25 / max(LdotH * LdotH, 1e-4));
    return DistributionGGX(NdotH, coatRoughness * coatRoughness) * Vc * Fc;
}
// Puts the coat over one light's base response (Filament surfaceShading): base x (1 - Fc) + coat x N.L. base already
// carries its own cosine terms; the light's radiance is applied by the caller. Shared by the sun branches of the
// deferred and forward passes and by SurfaceLayers (PBR_DirectLighting.hlsli) for point / spot lights.
float3 ClearCoatOverBase(float3 base, float NdotH, float LdotH, float NdotL, float strength, float coatRoughness)
{
    if (strength <= 0.0) {
        return base;
    }
    float Fc;
    float coat = ClearCoatSpecular(NdotH, LdotH, strength, coatRoughness, Fc);
    return base * (1.0 - Fc) + coat * NdotL;
}

// Sheen: 0.078125 -> 20/255 ~0.078 through UNORM8 (StylizedPbr starts above 0.09375).
bool IsSheenShading(float selector)             { return selector > 0.0625 && selector < 0.09375; }

// Sheen layer (ShadingModel::Sheen, task 20261030-todo045 P9 9b), Filament's sheen lobe: the Charlie distribution
// (Estevez & Kulla 2017) with alpha = roughness^2 and Neubelt & Pettineo 2013's visibility, tinted by the sheen colour
// (no Fresnel). The colour arrives as RGB565 of sqrt(colour) split over two UNORM8 channels (SurfaceMaterial.h
// EncodeSpecularWorkflowChannel), so a GBuffer pixel and the forward material constant decode the same value.
float3 DecodeSheenColor(float2 packed)
{
    uint bits = ((uint)round(saturate(packed.x) * 255.0) << 8) | (uint)round(saturate(packed.y) * 255.0);
    float3 c = float3((bits >> 11) & 31u, (bits >> 5) & 63u, bits & 31u) / float3(31.0, 63.0, 31.0);
    return c * c;
}

float SheenSpecular(float NdotH, float NdotV, float NdotL, float sheenRoughness)
{
    float invAlpha = 1.0 / max(sheenRoughness * sheenRoughness, MIN_GGX_ALPHA);
    float sin2h = max(1.0 - NdotH * NdotH, 0.0078125);
    float D = (2.0 + invAlpha) * pow(sin2h, 0.5 * invAlpha) / (2.0 * 3.14159265);
    float V = 1.0 / max(4.0 * (NdotL + NdotV - NdotL * NdotV), 1e-4);
    return D * V;
}

// Directional albedo of SheenSpecular, E(N.V, roughness) = integral of D V N.L over the hemisphere, clamped to 1
// (Neubelt's visibility goes above 1 at grazing views of smooth sheen). Rows sqrt(roughness) = 0..1, columns
// sqrt(N.V) = 0..1 in 16 steps; N.V 0 is taken at 0.005. Filament reads the same quantity from its DFG LUT's
// third channel; this table spares that texture. .claude/scenarios/sheen.py integrates it again and checks it.
static const float SHEEN_ALBEDO[17 * 17] = {
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 0.4045, 0.1011, 0.0162, 0.0014, 0.0001, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000,
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 0.4045, 0.1011, 0.0162, 0.0014, 0.0001, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000,
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 0.4045, 0.1011, 0.0162, 0.0014, 0.0001, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000,
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 0.4045, 0.1011, 0.0162, 0.0014, 0.0001, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000,
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 0.6715, 0.2632, 0.0802, 0.0176, 0.0025, 0.0002, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000, 0.0000,
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 0.9191, 0.5171, 0.2569, 0.1094, 0.0383, 0.0104, 0.0020, 0.0002, 0.0000, 0.0000, 0.0000, 0.0000,
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 0.9738, 0.6550, 0.4095, 0.2344, 0.1205, 0.0540, 0.0203, 0.0060, 0.0012, 0.0001, 0.0000, 0.0000,
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 0.9358, 0.6983, 0.4966, 0.3339, 0.2098, 0.1212, 0.0629, 0.0282, 0.0103, 0.0027, 0.0004, 0.0000,
    1.0000, 1.0000, 1.0000, 1.0000, 1.0000, 0.8650, 0.6898, 0.5319, 0.3945, 0.2795, 0.1872, 0.1168, 0.0662, 0.0329, 0.0132, 0.0035, 0.0002,
    1.0000, 1.0000, 1.0000, 1.0000, 0.9248, 0.7891, 0.6584, 0.5360, 0.4243, 0.3251, 0.2393, 0.1676, 0.1099, 0.0657, 0.0340, 0.0134, 0.0022,
    1.0000, 1.0000, 1.0000, 0.9211, 0.8211, 0.7196, 0.6199, 0.5243, 0.4343, 0.3511, 0.2757, 0.2087, 0.1506, 0.1017, 0.0620, 0.0315, 0.0098,
    0.9395, 0.9395, 0.8869, 0.8155, 0.7387, 0.6601, 0.5821, 0.5061, 0.4331, 0.3639, 0.2990, 0.2391, 0.1845, 0.1355, 0.0924, 0.0555, 0.0250,
    0.8339, 0.8339, 0.7920, 0.7352, 0.6740, 0.6112, 0.5483, 0.4865, 0.4264, 0.3685, 0.3132, 0.2606, 0.2110, 0.1647, 0.1217, 0.0823, 0.0467,
    0.7557, 0.7557, 0.7211, 0.6742, 0.6237, 0.5717, 0.5196, 0.4682, 0.4178, 0.3688, 0.3213, 0.2754, 0.2311, 0.1886, 0.1479, 0.1089, 0.0718,
    0.6973, 0.6973, 0.6677, 0.6276, 0.5846, 0.5403, 0.4960, 0.4521, 0.4090, 0.3668, 0.3257, 0.2855, 0.2462, 0.2079, 0.1703, 0.1334, 0.0971,
    0.6532, 0.6532, 0.6272, 0.5920, 0.5543, 0.5156, 0.4769, 0.4386, 0.4009, 0.3640, 0.3279, 0.2924, 0.2575, 0.2231, 0.1890, 0.1550, 0.1208,
    0.6197, 0.6197, 0.5962, 0.5645, 0.5307, 0.4961, 0.4615, 0.4274, 0.3939, 0.3611, 0.3289, 0.2972, 0.2660, 0.2351, 0.2042, 0.1732, 0.1418,
};

float SheenAlbedo(float NdotV, float sheenRoughness)
{
    float x = sqrt(saturate(NdotV)) * 16.0;
    float y = sqrt(saturate(sheenRoughness)) * 16.0;
    uint i = min((uint)x, 15u);
    uint j = min((uint)y, 15u);
    float fx = x - i;
    float fy = y - j;
    float lo = lerp(SHEEN_ALBEDO[j * 17 + i], SHEEN_ALBEDO[j * 17 + i + 1], fx);
    float hi = lerp(SHEEN_ALBEDO[(j + 1) * 17 + i], SHEEN_ALBEDO[(j + 1) * 17 + i + 1], fx);
    return lerp(lo, hi, fy);
}

// Filament's sheenScaling: what the sheen reflects is taken off the base, 1 - max(colour) x E(N.V). 1 without sheen.
float SheenBaseScaling(float3 sheenColor, float NdotV, float sheenRoughness)
{
    return 1.0 - max(max(sheenColor.r, sheenColor.g), sheenColor.b) * SheenAlbedo(NdotV, sheenRoughness);
}

// Puts the sheen over one light's base response, as ClearCoatOverBase: base x scaling + sheen x N.L.
float3 SheenOverBase(float3 base, float NdotH, float NdotV, float NdotL, float3 sheenColor, float sheenRoughness,
                     float baseScaling)
{
    if (!any(sheenColor > 0.0)) {
        return base;
    }
    return base * baseScaling + sheenColor * (SheenSpecular(NdotH, NdotV, NdotL, sheenRoughness) * NdotL);
}

// Iridescence: 0.0078125 -> 2/255 ~0.0078 through UNORM8 (Standard is exactly 0, Subsurface starts above 0.015625).
bool IsIridescenceShading(float selector)       { return selector > 0.00196 && selector < 0.015625; }

// Film thickness (nm) and IOR from the specularWorkflow .g / .b channels (SurfaceMaterial.h EncodeSpecularWorkflowChannel).
float DecodeIridescenceThickness(float packed) { return saturate(packed) * 1000.0; }
float DecodeIridescenceIor(float packed)       { return 1.0 + 2.0 * saturate(packed); }

// CIE XYZ colour matching functions integrated against cos(2 pi OPD / lambda + shift), from the Gaussian fit in Fourier
// space of Belcour & Barla 2017 (their supplemental code; the same constants are in the Khronos glTF Sample Viewer).
// opd in nm. Returns linear Rec.709 (sRGB primaries); OPD 0 with no shift gives XYZ (1, 1, 1).
float3 IridescenceSensitivity(float opd, float3 shift)
{
    const float pi = 3.14159265;
    const float phase = 2.0 * pi * opd * 1.0e-9;
    const float3 val = float3(5.4856e-13, 4.4201e-13, 5.2481e-13);
    const float3 pos = float3(1.6810e+06, 1.7953e+06, 2.2084e+06);
    const float3 var = float3(4.3278e+09, 9.3046e+09, 6.6121e+09);
    float3 xyz = val * sqrt(2.0 * pi * var) * cos(pos * phase + shift) * exp(-phase * phase * var);
    xyz.x += 9.7470e-14 * sqrt(2.0 * pi * 4.5282e+09) * cos(2.2399e+06 * phase + shift.x) * exp(-4.5282e+09 * phase * phase);
    xyz /= 1.0685e-7;
    return float3( 3.2404542 * xyz.x - 1.5371385 * xyz.y - 0.4985314 * xyz.z,
                  -0.9692660 * xyz.x + 1.8760108 * xyz.y + 0.0415560 * xyz.z,
                   0.0556434 * xyz.x - 0.2040259 * xyz.y + 1.0572252 * xyz.z);
}

// Thin-film iridescence (ShadingModel::Iridescence, task 20261030-todo045 P9 9e), glTF KHR_materials_iridescence after
// Belcour & Barla 2017, "A Practical Extension to Microfacet Theory for the Modeling of Varying Iridescence": a dielectric
// film (filmIor, thicknessNm) between air and the base, whose IOR comes from F0. Airy summation to the second order,
// integrated against the XYZ sensitivities. Returns the reflectance that replaces Schlick's F, blended by the strength.
// The film fades into air over the first 30 nm so thickness 0 has no film (the Sample Viewer's ramp ends at 0.03 nm).
float3 IridescenceFresnel(float cosTheta1, float filmIor, float thicknessNm, float3 baseF0)
{
    const float pi = 3.14159265;
    const float eta2 = lerp(1.0, filmIor, smoothstep(0.0, 30.0, thicknessNm));
    // Snell into the film; total internal reflection only when the film is optically thinner than air.
    const float sinTheta2Sq = (1.0 / (eta2 * eta2)) * (1.0 - cosTheta1 * cosTheta1);
    const float cosTheta2Sq = 1.0 - sinTheta2Sq;
    if (cosTheta2Sq < 0.0) {
        return 1.0;
    }
    const float cosTheta2 = sqrt(cosTheta2Sq);

    // Air / film interface.
    const float r0 = ((eta2 - 1.0) / (eta2 + 1.0)) * ((eta2 - 1.0) / (eta2 + 1.0));
    const float R12 = FresnelSchlick(cosTheta1, r0).x;
    const float T121 = 1.0 - R12;
    const float phi12 = eta2 < 1.0 ? pi : 0.0;
    const float phi21 = pi - phi12;

    // Film / base interface: the base IOR per channel from its F0.
    const float3 sqrtF0 = sqrt(clamp(baseF0, 0.0, 0.9999));
    const float3 baseIor = (1.0 + sqrtF0) / (1.0 - sqrtF0);
    const float3 r1 = ((baseIor - eta2) / (baseIor + eta2)) * ((baseIor - eta2) / (baseIor + eta2));
    const float3 R23 = FresnelSchlick(cosTheta2, r1);
    const float3 phi23 = float3(baseIor.x < eta2 ? pi : 0.0, baseIor.y < eta2 ? pi : 0.0, baseIor.z < eta2 ? pi : 0.0);

    const float opd = 2.0 * eta2 * thicknessNm * cosTheta2;
    const float3 phi = phi21 + phi23;

    const float3 R123 = clamp(R12 * R23, 1e-5, 0.9999);
    const float3 r123 = sqrt(R123);
    const float3 Rs = T121 * T121 * R23 / (1.0 - R123);

    float3 I = R12 + Rs;   // m = 0: the incoherent sum
    float3 Cm = Rs - T121;
    [unroll]
    for (int m = 1; m <= 2; ++m) {
        Cm *= r123;
        I += Cm * 2.0 * IridescenceSensitivity(m * opd, m * phi);
    }
    // The XYZ -> Rec.709 step can leave the gamut.
    return max(I, 0.0);
}

// The diffuse loses what the film reflects: Schlick's F lerped toward the film reflectance's largest channel.
float3 IridescenceDiffuseFresnel(float3 schlickF, float3 iridescenceF, float strength)
{
    return lerp(schlickF, max(max(iridescenceF.r, iridescenceF.g), iridescenceF.b), strength);
}

// Unnormalized UV tangent frame from screen-space derivatives of position and UV (Schuler, "Normal Mapping Without
// Precomputed Tangents"): vertices carry no tangents. T follows +u, B +v, both orthogonal to `n`. Returns false for a
// degenerate UV frame (duv all zero, or T and B parallel). Shared by PerturbNormal (GBufferEncode.hlsli) and
// AnisotropyDirection below.
bool UvTangentFrame(float3 n, float3 worldPos, float2 uv, out float3 T, out float3 B)
{
    float3 dp1 = ddx(worldPos);
    float3 dp2 = ddy(worldPos);
    float2 duv1 = ddx(uv);
    float2 duv2 = ddy(uv);

    float3 dp2perp = cross(dp2, n);
    float3 dp1perp = cross(n, dp1);
    T = dp2perp * duv1.x + dp1perp * duv2.x;
    B = dp2perp * duv1.y + dp1perp * duv2.y;

    // The guard only exists to avoid dividing by zero on a genuinely degenerate UV frame. It must be
    // scale-relative: T is the product of a world-space derivative and a UV derivative, so dot(T,T) scales with
    // the fourth power of the pixel footprint. Against a fixed absolute epsilon it silently drops below the bound
    // as the camera approaches -- at roughly half a metre dot(T,T) lands near 1e-14, so a 1e-12 cut switched
    // normal mapping OFF on close-up surfaces and left a hard seam where the threshold was crossed. Comparing
    // against the same order of magnitude keeps the test dimensionless, so only real degeneracy trips it.
    float maxLen   = max(dot(T, T), dot(B, B));
    float dpScale  = max(dot(dp1, dp1), dot(dp2, dp2));
    float duvScale = max(dot(duv1, duv1), dot(duv2, duv2));
    return maxLen > 1e-8 * dpScale * duvScale;
}

// Anisotropic: 0.21875 -> 56/255 ~0.2196 through UNORM8 (StylizedPbr's lower range ends at 0.1875).
bool IsAnisotropicShading(float selector)       { return selector > 0.1875 && selector < 0.25; }

// Anisotropic GGX (ShadingModel::Anisotropic, task 20261030-todo045 P9 9c), as glTF KHR_materials_anisotropy: the
// lobe is stretched along the anisotropy direction T, alpha_t = lerp(alpha, 1, strength^2), alpha_b = alpha.
// x = alpha along T, y = alpha along B = cross(N, T). strength 0 gives the isotropic DistributionGGX /
// V_SmithGGXCorrelated exactly (anisotropic-ggx.py checks the reduction and the normalization).
float2 AnisotropicAlpha(float roughness, float strength)
{
    float a = max(roughness * roughness, MIN_GGX_ALPHA);
    return float2(lerp(a, 1.0, saturate(strength) * saturate(strength)), a);
}

// Burley 2012's anisotropic GGX in the glTF sample viewer's form, D = a2 w2^2 / PI with a2 = alpha_t alpha_b.
float D_GGXAnisotropic(float NdotH, float TdotH, float BdotH, float2 alpha)
{
    float a2 = alpha.x * alpha.y;
    float3 f = float3(alpha.y * TdotH, alpha.x * BdotH, a2 * NdotH);
    float w2 = a2 / dot(f, f);
    return a2 * w2 * w2 / 3.14159265;
}

// Height-correlated anisotropic Smith visibility (Heitz 2014), as the glTF sample viewer's V_GGX_anisotropic.
float V_SmithGGXCorrelatedAnisotropic(float NdotV, float NdotL, float TdotV, float BdotV, float TdotL, float BdotL,
                                      float2 alpha)
{
    float lambdaV = NdotL * length(float3(alpha.x * TdotV, alpha.y * BdotV, NdotV));
    float lambdaL = NdotV * length(float3(alpha.x * TdotL, alpha.y * BdotL, NdotL));
    return saturate(0.5 / max(lambdaV + lambdaL, 1e-5));
}

// D x V of the anisotropic lobe for one light: replaces DistributionGGX x V_SmithGGXCorrelated. T is unit and
// orthogonal to N; the cosines are the caller's (already clamped) values.
float AnisotropicSpecularDV(float3 N, float3 T, float3 V, float3 L, float3 H, float NdotV, float NdotL, float NdotH,
                            float roughness, float strength)
{
    float3 B = cross(N, T);
    float2 alpha = AnisotropicAlpha(roughness, strength);
    return D_GGXAnisotropic(NdotH, dot(T, H), dot(B, H), alpha) *
           V_SmithGGXCorrelatedAnisotropic(NdotV, NdotL, dot(T, V), dot(B, V), dot(T, L), dot(B, L), alpha);
}

// Normal for the indirect specular lookups (IBL, sky, reflection probes): the glTF sample viewer's
// getIBLRadianceAnisotropy / Filament's bent reflection. V is bent toward the plane across the smooth direction B,
// by (1 - strength (1 - roughness))^4, so the reflection streaks along T. The cube is still sampled with the
// isotropic roughness.
float3 AnisotropicBentNormal(float3 N, float3 T, float3 V, float roughness, float strength)
{
    float3 B = cross(N, T);
    float3 anisoTangent = cross(B, V);
    float3 anisoNormal = cross(anisoTangent, B);
    float bend = 1.0 - saturate(strength) * (1.0 - roughness);
    bend *= bend;
    // Strength 1 at roughness 0 with V along B leaves both terms near zero: keep N instead of normalizing zero.
    float3 bent = lerp(anisoNormal, N, bend * bend);
    return dot(bent, bent) > 1e-8 ? normalize(bent) : N;
}

// Anisotropy direction at a pixel: the +u UV tangent rotated by `rotation` (radians, toward +v) around N. Falls back
// to a fixed tangent orthogonal to N where the UVs are degenerate, so the lobe stays finite. Needs screen derivatives
// (call outside per-pixel branches).
float3 AnisotropyDirection(float3 N, float3 worldPos, float2 uv, float rotation)
{
    float3 T, B;
    bool valid = UvTangentFrame(N, worldPos, uv, T, B);
    T -= N * dot(N, T);
    if (!valid || dot(T, T) <= 1e-8 * dot(B, B)) {
        T = abs(N.y) < 0.999 ? cross(float3(0.0, 1.0, 0.0), N) : cross(N, float3(1.0, 0.0, 0.0));
    }
    T = normalize(T);
    // Rotate toward the UV +v side: cross(N, T) points to -v on mirrored UVs, so follow B's side.
    float3 bitangent = cross(N, T);
    if (valid && dot(B, bitangent) < 0.0) {
        bitangent = -bitangent;
    }
    float s, c;
    sincos(rotation, s, c);
    return T * c + bitangent * s;
}

// The GBuffer stores the world-space anisotropy direction octahedrally in specularWorkflow.gb (8 + 8 bits; the
// octahedral map of GI_ProbeVisibility.hlsli). The decoded direction is made orthogonal to the stored normal again.
float2 EncodeAnisotropyDirection(float3 T)
{
    return GI_VisOctEncode(T) * 0.5 + 0.5;
}

float3 DecodeAnisotropyDirection(float2 packed, float3 N)
{
    float3 T = GI_VisOctDecode(packed * 2.0 - 1.0);
    T -= N * dot(N, T);
    float len2 = dot(T, T);
    return len2 > 1e-8 ? T * rsqrt(len2) : (abs(N.y) < 0.999 ? normalize(cross(float3(0.0, 1.0, 0.0), N))
                                                              : normalize(cross(N, float3(1.0, 0.0, 0.0))));
}
// Burley d per colour (m) from the material's radius ratios and the global maximum radius (u_subsurfaceParams.y);
// shared by the screen-space blur, the 11c transmission and the forward pre-integrated term.
float3 SubsurfaceBurleyD(float3 radiusRatio, float maxRadius)
{
    return max(saturate(radiusRatio) * maxRadius, 1e-5) / 8.0;
}

// Pre-integrated skin diffuse (Penner & Borshukov 2011, GPU Pro 2): saturate(N.L) convolved with the
// diffusion profile around a ring of radius curvatureRadius, per colour. Same Burley profile as the
// screen-space blur, R(x) = exp(-x/d) + exp(-x/(3d)) with x the chord length. Integrated numerically
// in symmetric pairs over the arc instead of baking a LUT; d -> 0 or a flat surface returns saturate(N.L).
// Forward path only (task 20261030-todo045 P11 11d); .claude/scenarios/subsurface-preintegrated.py mirrors it.
float3 PreintegratedSkinDiffuse(float NdotL, float3 d, float curvatureRadius)
{
    // 12 pairs over 20 d of arc, packed toward the centre (arc position t^2, weight times the Jacobian t), stay
    // within 0.004 of a dense ring integral for d / r up to 1.25 and colours down to 0.05 of the largest d (the
    // scenario checks it). Even spacing missed the narrow colours by 0.05; 10 d missed the slow exp(-x/3d) tail.
    const int PAIRS = 12;
    float c = clamp(NdotL, -1.0, 1.0);
    float s = sqrt(saturate(1.0 - c * c));
    float r = max(curvatureRadius, 1e-4);
    float arc = min(20.0 * max(max(d.r, d.g), d.b), 3.14159265 * r);
    float3 sumW = 0.0;
    float3 sumWLit = 0.0;
    [unroll]
    for (int k = 0; k < PAIRS; ++k) {
        float t = (k + 0.5) / PAIRS;
        float x = t * t * arc / r;
        float sx, cx;
        sincos(x, sx, cx);
        float chord = 2.0 * r * sin(0.5 * x);
        float3 w = (exp(-chord / d) + exp(-chord / (3.0 * d))) * t;
        sumW += w;
        sumWLit += w * (saturate(c * cx - s * sx) + saturate(c * cx + s * sx));
    }
    // A colour whose d is far below the largest one can underflow every weight: it scatters too little to matter.
    return lerp(saturate(c).xxx, sumWLit / max(2.0 * sumW, 1e-30), (float3)(sumW > 1e-30));
}
// StylizedPbr: 0.125 -> ~0.125, 0.875 -> ~0.875 through UNORM8. The lower range leaves 0.0625..0.09375 to Sheen
// and 0.1875..0.25 to Anisotropic.
bool IsStylizedPbrShading(float selector)
{
    return (selector > 0.09375 && selector < 0.1875) || (selector > 0.8125 && selector < 0.9375);
}
// Toon face with SDF face shadow: written by OpaqueGBuffer_PS only (0.375 -> ~0.376 through UNORM8).
// specularWorkflow.r then holds the face-shadow lit factor in place of N.L, and .g the toon specular
// strength that other toon pixels keep in .r (SurfaceMaterial::toonSpecular).
bool IsToonFaceShading(float selector)          { return selector > 0.25 && selector < 0.4375; }
// Toon hair (SurfaceMaterial::toonHair): 0.625 -> ~0.624 through UNORM8.
bool IsToonHairShading(float selector)          { return selector > 0.5625 && selector < 0.75; }
bool IsSpecularGlossinessWorkflow(float selector) { return selector >= 0.75; }

// ---------------------------------------------------------------------------
// Stylized PBR (ShadingModel::StylizedPbr)
//
// After Mitchell, Francke & Eng, "Illustrative Rendering in Team Fortress 2" (NPAR 2007): keep a
// physically based specular and indirect term, warp only the view-independent diffuse, and add a
// rim term masked toward the sky. Our warp is an analytic smoothstep instead of TF2's 1D ramp
// texture (no per-material ramp channel in the GBuffer).
// ---------------------------------------------------------------------------

// t = N.L x shadow visibility. rampBlend 0 returns t (plain Lambert), 1 a soft step at `threshold`.
// The lower edge never goes below 0, so t = 0 (back face, cast shadow) stays 0.
float StylizedDiffuseWarp(float t, float threshold, float softness, float rampBlend)
{
    const float soft = max(softness, 1e-4);
    const float stepped = smoothstep(max(threshold - soft, 0.0), threshold + soft, t);
    return lerp(t, stepped, saturate(rampBlend));
}

// TF2-style dedicated rim (without its rim mask texture): Fresnel-like (1 - N.V)^p, kept to
// normals that face up so the rim reads as sky light rather than a halo around the whole silhouette.
float StylizedRimTerm(float NdotV, float NdotUp, float power)
{
    return pow(saturate(1.0 - NdotV), max(power, 0.5)) * saturate(NdotUp);
}

// ---------------------------------------------------------------------------
// Cel shading (ShadingModel::Toon)
//
// Replaces the Cook-Torrance evaluation rather than post-processing it: quantizing a finished
// PBR result still leaves the specular lobe's gradient inside each band, which reads as "PBR
// with posterization" instead of cel shading.
// ---------------------------------------------------------------------------

// Quantizes lambert into `bands` steps. Shadow visibility is folded into the ramp input on
// purpose: quantizing lighting and shadow separately leaves the shadow terminator as a smooth
// PBR gradient next to hard-banded lighting, which looks like a bug rather than a style.
float ToonDiffuseRamp(float NdotL, float visibility, float bands, float softness, float shadowFloor)
{
    const float steps = max(bands, 1.0);
    const float t = saturate(NdotL) * saturate(visibility);
    const float scaled = t * steps;
    const float lower = floor(scaled);
    // Smoothstep across the step edge; without it the band boundary aliases badly on curved
    // surfaces, which is the usual giveaway of a naive floor()-based ramp.
    const float edge = smoothstep(0.0, max(softness * steps, 1e-4), scaled - lower);
    const float ramp = saturate((lower + edge) / steps);
    // Lift the darkest band off zero. A cel shadow is a darker *tone*, not the absence of light;
    // leaving it at 0 makes every surface facing away from the key light read as a black hole,
    // which is what the first version of this looked like.
    return lerp(shadowFloor, 1.0, ramp);
}

// P1: colours the shadow side of a ToonDiffuseRamp result. The tint is full at the shadow floor and
// fades out toward the lit band, so a saturated tint reads as a coloured shadow tone (the usual
// "shadow colour" control of cel shaders) rather than a filter over the whole surface.
// tint = (1,1,1) returns the ramp unchanged (lerp(1, 1, t) is exactly 1).
// Lit fraction of a ToonDiffuseRamp result: 0 at the shadow floor, 1 in the lit band. The tint (P1) and
// the halftone (P2) must both use this one function, or their shadow edges drift apart.
float ToonShadowLitFraction(float ramp, float shadowFloor)
{
    return saturate((ramp - shadowFloor) / max(1.0 - shadowFloor, 1e-4));
}

float3 ToonTintRamp(float ramp, float shadowFloor, float3 tint)
{
    const float lit = ToonShadowLitFraction(ramp, shadowFloor);
    return ramp * lerp(tint, float3(1.0, 1.0, 1.0), lit);
}

// P2: screen-space halftone on the shadow side of a ToonDiffuseRamp result (threshold halftoning on a
// rotated screen grid, Freudenberg, Masuch & Strothotte 2002). Ink coverage follows the shadow depth
// t = 1 - lit (lit as in ToonTintRamp), so the lit band gets no ink and the shadow floor the most.
// params = u_toonHalftone: x ink strength (0 = off, returns 1), y cell px, z angle rad, w 0 dots / 1 lines.
// Dots: f = pi d^2 (d = distance from the cell centre in cells) -> covered area ~ t up to t = pi/4.
// Lines: f = |frac(v) - 0.5| * 2 -> covered width = min(t, pi/4). A pixel is inked where f < t; the edge is
// anti-aliased over one pixel from the analytic gradient of f (no ddx/ddy: this runs in a
// per-pixel branch, where screen derivatives are undefined). Returns the diffuse multiplier.
float ToonHalftoneFactor(float ramp, float shadowFloor, float2 pixelPos, float4 params)
{
    const float strength = saturate(params.x);
    if (strength <= 0.0) {
        return 1.0;
    }
    float t = 1.0 - ToonShadowLitFraction(ramp, shadowFloor);
    const float cellPx = max(params.y, 1.0);
    float s, c;
    sincos(params.z, s, c);
    const float2 grid = float2(c * pixelPos.x + s * pixelPos.y, -s * pixelPos.x + c * pixelPos.y) / cellPx;
    float f;
    float gradPx;
    if (params.w > 0.5) {
        f = abs(frac(grid.y) - 0.5) * 2.0;
        gradPx = 2.0 / cellPx;
        // Same coverage cap as the dots (pi/4): at t = 1 lines would merge into a flat fill and the
        // shadow floor, the whole shadow side under `toon preset hard`, would show no hatching.
        t = min(t, 0.78539816);
    } else {
        const float2 d = frac(grid) - 0.5;
        const float r = length(d);
        f = 3.14159265 * r * r;
        gradPx = max(2.0 * 3.14159265 * r / cellPx, 1e-4);
    }
    const float halfWidth = 0.5 * gradPx;
    const float ink = (t <= 0.0) ? 0.0 : (1.0 - smoothstep(t - halfWidth, t + halfWidth, f));
    return lerp(1.0, 1.0 - strength, ink);
}

// Flat highlight instead of a GGX lobe: on/off across a threshold with a soft edge.
float ToonSpecularTerm(float NdotH, float threshold, float softness)
{
    const float soft = max(softness, 1e-4);
    return smoothstep(threshold - soft, threshold + soft, NdotH);
}

// Toon hair highlight (angel ring). Scheuermann, "Hair Rendering and Shading", GDC 2004:
// Kajiya-Kay strand specular sin(T,H) on a tangent shifted along the normal, one lobe per
// Marschner highlight. The toon version thresholds sin(T,H) instead of raising it to a power.
//
// The GBuffer has no tangent, so the strand direction is the head "up" projected onto the
// shading plane: strands run crown to tip. That is an approximation of ours, not Scheuermann's
// (he reads T from the mesh); it makes the band a ring around the skull, which is the anime look,
// and needs smooth normals -- the same requirement the projected-sphere angel rings have.
// Returns 0 where the normal is parallel to up (the crown), where the strand direction is undefined.
float3 ToonHairStrandTangent(float3 N, float3 up)
{
    const float3 t = up - N * dot(N, up);
    const float len2 = dot(t, t);
    return len2 > 1e-6 ? t * rsqrt(len2) : float3(0.0, 0.0, 0.0);
}

// width: band half-width in 1 - sin(T,H); softness: smoothstep half-width around that edge.
float ToonHairBand(float3 T, float3 N, float3 H, float shift, float width, float softness)
{
    if (dot(T, T) < 0.5) {
        return 0.0;
    }
    const float3 shifted = normalize(T + shift * N);
    const float dotTH = dot(shifted, H);
    const float sinTH = sqrt(saturate(1.0 - dotTH * dotTH));
    const float dirAtten = smoothstep(-1.0, 0.0, dotTH);
    const float edge = 1.0 - width;
    const float soft = max(softness, 1e-4);
    return dirAtten * smoothstep(edge - soft, edge + soft, sinTH);
}

// Fresnel-shaped edge light, the third element that reads as "anime" alongside bands and outline.
//
// Kept as a smooth falloff rather than a thresholded step. An earlier version ran the Fresnel
// through smoothstep around a fixed 0.5: with the default power of 3 that only fires below
// N.V ~= 0.19, a sliver a couple of pixels wide, so the rim was invisible in practice. A hard
// rim band would also duplicate what the outline pass already draws.
float ToonRimTerm(float NdotV, float NdotL, float power)
{
    const float rim = pow(saturate(1.0 - NdotV), max(power, 1e-3));
    // Gated by the key light so the rim wraps the lit silhouette instead of ringing the whole
    // object uniformly, which is how it is normally drawn.
    return rim * smoothstep(0.0, 0.35, NdotL);
}

float ReflectionCoverage(float reflectionAlpha,
                         float reflectionStrength,
                         float materialReflectionMask,
                         float roughness)
{
    const float roughnessVisibility = 1.0 - smoothstep(0.65, 1.0, roughness);
    return saturate(reflectionAlpha * reflectionStrength) * materialReflectionMask * roughnessVisibility;
}

float SpecularOcclusion(float ao, float NdotV, float roughness)
{
    const float exponent = exp2(-16.0 * roughness - 1.0);
    return saturate(pow(saturate(NdotV + ao), exponent) - 1.0 + ao);
}

// Horizon occlusion (Lagarde & de Rousiers, "Moving Frostbite to PBR", SIGGRAPH 2014
// course notes): split-sum specular IBL samples the pre-filtered environment along the
// mirror reflection vector R, but at grazing angles R can dip below the local geometric
// surface even while the shading normal keeps NdotV positive (curved/low-poly geometry,
// bump/normal maps). SpecularOcclusion above has no notion of the geometric surface and
// happily returns full visibility, so the prefiltered cube leaks light through geometry
// that should be occluding it. Fading the response out as dot(R, Ngeo) goes negative
// removes that leak. horizon = saturate(1 + dot(R, Ngeo)), squared to sharpen the falloff.
float HorizonOcclusion(float3 reflectionDir, float3 geometricNormal)
{
    float horizon = saturate(1.0 + dot(reflectionDir, geometricNormal));
    return horizon * horizon;
}

// Shared indirect-specular occlusion term for both the deferred and forward lighting
// passes (DeferredLighting_PS.hlsl / CookTorranceGGX_PS.hlsl). Dielectrics blend toward
// the cheaper ao^2 falloff while metals use the full SpecularOcclusion curve, so a fully
// metallic surface does not lose its whole reflection under mild AO; HorizonOcclusion is
// then applied on top to catch reflection vectors that point below the geometric surface.
// Keeping this in one place means the two passes cannot silently drift apart and disagree
// about how occluded the same surface's specular response is.
float ComputeSpecularOcclusionWithHorizon(float ao, float NdotV, float roughness, float metallic, float horizon)
{
    float so = lerp(ao * ao, saturate(SpecularOcclusion(ao, NdotV, roughness)), saturate(metallic));
    return so * horizon;
}

float ComputeSpecularOcclusion(float ao, float NdotV, float roughness, float metallic, float3 reflectionDir, float3 geometricNormal)
{
    return ComputeSpecularOcclusionWithHorizon(ao, NdotV, roughness, metallic,
                                               HorizonOcclusion(reflectionDir, geometricNormal));
}

float ReflectionMaterialMask(float reflectionStrength)
{
    return saturate(reflectionStrength);
}

#endif // SASAMI_PBR_BRDF_HLSLI
