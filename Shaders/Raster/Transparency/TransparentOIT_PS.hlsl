#define PSMain CookTorranceGGX_EvaluateForOIT
#include "Raster/Lighting/PBR/CookTorranceGGX_PS.hlsl"
#undef PSMain

struct OITOutput
{
    float4 accum : SV_TARGET0;
    float4 revealage : SV_TARGET1;
};

OITOutput PSMain(PSInput input)
{
    PSOutput lit = CookTorranceGGX_EvaluateForOIT(input);
    float alpha = saturate(lit.color.a);
    // lit.albedo is the material albedo with any clustered decal already blended in; painted areas are
    // opaque (alpha 1 from PSMain), so they lose the transmission shell too.
    float3 baseColor = lit.albedo.rgb;
    float transmission = saturate(u_materialReflectionParams.y) * (1.0 - g_decalCoverage);
    float shellStrength = max(u_materialTransparencyParams.x, 0.0);
    // Under paint, the decal's metallic (lit.material.g) instead of the material's.
    float metallic = saturate(lerp(u_materialParams.x, lit.material.g, g_decalCoverage));
    float3 Vvec = u_cameraPos.xyz - input.worldPos;
    float vLen = length(Vvec);
    float3 V = (vLen > 1e-5) ? (Vvec / vLen) : float3(0.0, 0.0, 1.0);
    float3 N = normalize(input.worldN);
    float nDotV = saturate(dot(N, V));
    float fresnelEdge = pow(1.0 - nDotV, 5.0);

    // Alpha blend and transmission are separate controls. The lit BSDF can be
    // very dark when no reflection/IBL source is available, which makes
    // alpha-blended glass disappear. Preserve a visible surface tint for
    // coverage alpha, and keep a Fresnel shell for transmissive glass.
    float alphaBlendSurface = 1.0 - transmission * 0.45;
    float transmissionShell = transmission * shellStrength * (0.22 + 0.42 * fresnelEdge);
    float surfaceVisibility = saturate(max(alphaBlendSurface, transmissionShell) * (1.0 - metallic));
    float3 shellTint = baseColor * transmission * shellStrength * (0.08 + 0.35 * fresnelEdge) * (1.0 - metallic);
    // `render.transmission rough` (bit 512): PSMain already adds the scene behind for the transmitted share, so the
    // floor applies only to the rest; a clear glass would otherwise turn milky white.
    if ((((int)(u_lightCounts.w + 0.5)) & 512) != 0) {
        surfaceVisibility *= 1.0 - transmission;
        shellTint = 0.0;
    }
    float3 transparentRadiance = max(lit.color.rgb, baseColor * surfaceVisibility + shellTint);

    // Coverage alpha controls revealage in weighted blended OIT. For
    // transmissive surfaces, keep a small Fresnel-weighted shell so low-alpha
    // glass still has a readable silhouette without making face-on regions
    // opaque.
    float shellAlpha = transmission * shellStrength * (0.04 + 0.28 * fresnelEdge) * (1.0 - metallic);
    float coverageAlpha = saturate(max(alpha, shellAlpha));

    // Weighted blended OIT: accumulate premultiplied transparent radiance and
    // multiplicative revealage. This is order independent, but still an
    // approximation for thick/nested media.
    float z = saturate(input.position.z);
    // Weighted Blended OIT (McGuire & Bavoil 2013) wants nearer fragments to weigh more.
    // Under reverse-Z, z increases toward the camera (near = 1.0, far = 0.0), so the
    // depth-weight term is now (0.1 + z * 0.9) instead of (1.0 - z * 0.9): larger z (near)
    // now yields a larger weight, matching the original near-favoring intent.
    float weight = clamp(pow(min(1.0, coverageAlpha * 10.0) + 0.01, 3.0) *
                         100000000.0 *
                         pow(0.1 + z * 0.9, 3.0),
                         0.01,
                         3000.0);

    OITOutput o;
    o.accum = float4(transparentRadiance * coverageAlpha * weight, coverageAlpha * weight);
    o.revealage = float4(coverageAlpha, coverageAlpha, coverageAlpha, coverageAlpha);
    return o;
}
