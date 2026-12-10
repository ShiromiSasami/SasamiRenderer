cbuffer CameraCB : register(b0)
{
    row_major float4x4 u_mvp;
    row_major float4x4 u_world;
    float4 u_materialBaseColor;
    float4 u_materialEmissiveRoughness;
    float4 u_materialParams;
    float4 u_materialSpecularWorkflow; // rgb: specular color, w: 0=metallic-roughness, 1=specular-glossiness
    float4 u_materialReflectionParams; // x: authored reflection strength, y: transmission, z: ior, w: thickness
    float4 u_materialVolumeParams; // rgb: attenuation color, w: attenuation distance
    float4 u_materialTransparencyParams; // x: transparent shell strength
}

Texture2D AlbedoTex    : register(t0);
Texture2DArray ShadowMapTex : register(t1);
TextureCube IrradianceTex    : register(t4);
TextureCube IblPrefilterTex  : register(t5);
Texture2D IblBrdfLutTex      : register(t6);
Texture2D OcclusionTex       : register(t7);
Texture2D ReflectionTex      : register(t8);
Texture2D RuntimeAOTex       : register(t9);
Texture2D SceneDepthTex      : register(t11);
Texture2DArray SpotShadowMapTex : register(t12);
Texture2DArray PointShadowMapTex : register(t15);
Texture2DArray<float4> ShadowVSMTex : register(t13);
Texture2D<float> TransparentBackfaceDistanceTex : register(t14);
Texture2D EmissiveTex : register(t18); // sRGB view; white fallback keeps emissive = factor
SamplerState LinearWrap : register(s0);

// s1: depth comparison sampler for shadow PCF (clamped, LESS_EQUAL). See MakeShadowComparisonSampler.
SamplerComparisonState ShadowCmp : register(s1);
#include "Shared/Common/LightCB.hlsli"
#include "Raster/Geometry/Decal/ClusteredDecal.hlsli"
// Paint coverage of the clustered decals at this pixel, left for callers of PSMain (TransparentOIT_PS).
static float g_decalCoverage = 0.0;
#include "RayTracing/GI/GI_Common.hlsli"
#include "PBR_LightTypes.hlsli"

StructuredBuffer<PointLight> u_pointLights : register(t2);
StructuredBuffer<SpotLight> u_spotLights : register(t3);

struct PSInput
{
    float4 position : SV_POSITION;
    float3 worldN   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float4 lightPos : TEXCOORD1;
    float3 worldPos : TEXCOORD2;
};

#include "PBR_BRDF.hlsli"
#include "PBR_IBL.hlsli"
#include "PBR_Shadow.hlsli"
#include "PBR_DirectLighting.hlsli"

struct PSOutput
{
    float4 color    : SV_TARGET0; // SceneColor    — final lit output
    float4 albedo   : SV_TARGET1; // GBufferAlbedo — base color RGB + alpha
    float4 normal   : SV_TARGET2; // GBufferNormal — world-space normal XYZ (encoded 0-1) + camera distance
    float4 material : SV_TARGET3; // GBufferMaterial - roughness(R) metallic(G) materialAo(B) reflectionMask(A)
    float4 emissive : SV_TARGET4; // GBufferEmissive — emissive color RGB + 0
};

#include "PBR_SpecularIbl.hlsli"

// Rough refractive transmission (`render.transmission rough`, LightCB u_lightCounts.w bit 512; task 20261030-todo045
// P9 9d), after the glTF Sample Viewer (KHR_materials_transmission / volume): the view ray is refracted into the
// surface, walked `thickness` metres to its exit point, and the opaque scene copy (t8) is read where that point
// lands on screen (thin-walled when thickness is 0: no offset). The Sample Viewer reads a mip of the copy at
// log2(width) * roughness * saturate(2 ior - 2); the copy here has no mips, so a 16-tap Vogel disk of the matching
// footprint (half a texel of that mip, at most 64 px) rotated per pixel stands in for it.
float3 SampleRoughTransmission(float3 worldPos, float3 N, float3 V, float ior, float thickness, float roughness,
                               float2 pixel, float2 screenSize)
{
    float2 uv = pixel / screenSize;
    if (thickness > 0.0) {
        float3 r = refract(-V, N, 1.0 / ior);
        if (dot(r, r) > 1e-6) {
            const float4 clip = mul(float4(worldPos + normalize(r) * thickness, 1.0), u_cameraPV);
            if (clip.w > 1e-4) {
                uv = clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
            }
        }
    }
    // Stop half a texel inside the edge: s0 is LinearWrap, so a uv of exactly 0 or 1 would blend in the far side.
    const float2 uvMin = 0.5 / screenSize;
    const float2 uvMax = 1.0 - uvMin;
    uv = clamp(uv, uvMin, uvMax);
    const float lod = log2(max(screenSize.x, 1.0)) * roughness * saturate(ior * 2.0 - 2.0);
    const float radiusPx = min(0.5 * exp2(lod), 64.0);
    if (radiusPx < 0.75) {
        return ReflectionTex.SampleLevel(LinearWrap, uv, 0).rgb;
    }
    // Interleaved gradient noise (Jimenez 2014) turns the disk per pixel so 16 taps do not leave copies of edges.
    const float angle0 = 6.2831853 * frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
    float3 sum = 0.0;
    [unroll]
    for (int k = 0; k < 16; ++k) {
        const float radius = sqrt((k + 0.5) / 16.0) * radiusPx;
        const float angle = angle0 + k * 2.3999632; // golden angle
        const float2 offset = float2(cos(angle), sin(angle)) * radius / screenSize;
        sum += ReflectionTex.SampleLevel(LinearWrap, clamp(uv + offset, uvMin, uvMax), 0).rgb;
    }
    return sum / 16.0;
}

PSOutput PSMain(PSInput i)
{
    float4 albedoSample = AlbedoTex.Sample(LinearWrap, i.uv);
    float3 albedo = albedoSample.rgb * i.color.rgb * u_materialBaseColor.rgb;
    float materialAlpha = saturate(albedoSample.a * i.color.a * u_materialBaseColor.a);

    const float4 materialTextureSample = OcclusionTex.Sample(LinearWrap, i.uv);
    const float aoSample = saturate(materialTextureSample.r);
    const float occlusionStrength = saturate(u_materialParams.y);
    float materialAo = lerp(1.0, aoSample, occlusionStrength);
    float runtimeAo = 1.0;

    // Runtime-generated AO (SSAO/RTAO) is bound at slot 8, register t9.
    // u_reflectionParams.zw is screen resolution (pixels), not a flag -- it is always
    // > 0.5 for any real viewport, so the old check here was dead. Sample unconditionally.
    {
        float2 screenUV = i.position.xy / u_reflectionParams.zw;
        runtimeAo = RuntimeAOTex.SampleLevel(LinearWrap, screenUV, 0).r;
    }
    const bool useSpecularGlossiness = IsSpecularGlossinessWorkflow(u_materialSpecularWorkflow.w);
    float metallic = useSpecularGlossiness ? 0.0 : saturate(u_materialParams.x);
    float roughness = saturate(u_materialEmissiveRoughness.w);
    float transmission = saturate(u_materialReflectionParams.y);
    float materialIor = max(u_materialReflectionParams.z, 1.0);
    float materialThickness = max(u_materialReflectionParams.w, 0.0);
    float3 attenuationColor = saturate(u_materialVolumeParams.rgb);
    float attenuationDistance = max(u_materialVolumeParams.w, 1e-4);
    if (!useSpecularGlossiness && u_materialParams.w > 0.5) {
        roughness = saturate(roughness * materialTextureSample.g);
        metallic = saturate(metallic * materialTextureSample.b);
    }
    const int aoMode = (int)(u_materialParams.z + 0.5);
    if (aoMode == 0) {
        runtimeAo = 1.0;
    }
    float ao = 1.0;
    if (aoMode == 0) {
        ao = materialAo;
    } else if (aoMode == 1) {
        ao = runtimeAo;
    } else if (aoMode == 2) {
        ao = runtimeAo;
    } else {
        ao = materialAo * runtimeAo;
    }
    const float rawAo = saturate(ao);
    // UE-style MinOcclusion: remap AO from [0,1] to [minOcc,1] so fully-occluded
    // areas never go completely dark.  u_shadowParams.w carries the floor value.
    // lerp(minOcc, 1.0, ao) = minOcc + (1-minOcc)*ao — equivalent to UE MinOcclusion.
    //
    // Indirect light is attenuated by this same value. It used to have its own unfloored
    // term built from materialAo * runtimeAo, which was wrong twice over: it skipped the
    // floor, so rawAo == 0 pixels lost 100% of GI/IBL while direct light stayed protected
    // (the black-edge mismatch), and it ignored aoMode, so selecting RuntimeAOOnly still
    // multiplied the indirect term by materialAo. One occlusion value, chosen by aoMode
    // above, now feeds both. Specular gets its own relaxation in ComputeSpecularOcclusion.
    {
        float minOcc = saturate(u_shadowParams.w);
        ao = minOcc + (1.0 - minOcc) * rawAo;
    }
    float3 N = normalize(i.worldN);
    // Pre-integrated skin (P11 11d): curvature radius = |dP| / |dN| over the pixel quad, taken before any
    // branch (derivatives). Flat faces give a huge radius, i.e. plain N.L.
    const float curvatureRadius = min(length(fwidth(i.worldPos)) / max(length(fwidth(N)), 1e-6), 1e3);
    // Clustered forward decals (`render.decal clustered`): the only decal mode that reaches translucent
    // surfaces. Paint makes the surface opaque where it covers it (no see-through under the splat).
    g_decalCoverage = ApplyClusteredDecals(i.worldPos, i.worldN, albedo, N, roughness, metallic);
    // ClearCoat (P9 9a), as in DeferredLighting_PS: strength / roughness in u_materialSpecularWorkflow.rg, and the
    // base made at least as rough as the coat.
    const float clearCoat = IsClearCoatShading(u_materialSpecularWorkflow.w) ? saturate(u_materialSpecularWorkflow.r) : 0.0;
    const float clearCoatRoughness = saturate(u_materialSpecularWorkflow.g);
    roughness = lerp(roughness, max(roughness, clearCoatRoughness), clearCoat);
    // Sheen (P9 9b), as in DeferredLighting_PS: packed colour in u_materialSpecularWorkflow.rg, roughness in .b.
    const float3 sheenColor = IsSheenShading(u_materialSpecularWorkflow.w) ? DecodeSheenColor(u_materialSpecularWorkflow.rg) : 0.0;
    const float sheenRoughness = saturate(u_materialSpecularWorkflow.b);
    // Anisotropic (P9 9c): strength in u_materialSpecularWorkflow.r, rotation / pi in .g. The direction needs
    // derivatives, so it is taken here; the condition is per draw.
    const float anisotropy = IsAnisotropicShading(u_materialSpecularWorkflow.w) ? saturate(u_materialSpecularWorkflow.r) : 0.0;
    float3 anisotropyT = 0.0;
    if (anisotropy > 0.0) {
        anisotropyT = AnisotropyDirection(N, i.worldPos, i.uv, u_materialSpecularWorkflow.g * 3.14159265);
    }
    materialAlpha = lerp(materialAlpha, 1.0, g_decalCoverage);
    transmission *= 1.0 - g_decalCoverage;
    float3 Vvec = u_cameraPos.xyz - i.worldPos;
    float vLen = length(Vvec);
    float3 V = (vLen > 1e-5) ? (Vvec / vLen) : float3(0.0, 0.0, 1.0);

    float3 F0 = useSpecularGlossiness
        ? saturate(u_materialSpecularWorkflow.rgb)
        : lerp(float3(0.04, 0.04, 0.04), albedo, metallic);
    const bool reflectionModeEnabled = (u_reflectionParams.x > 0.5);
    float authoredReflectionMask = ReflectionMaterialMask(u_materialReflectionParams.x);
    float physicalReflectionMask = useSpecularGlossiness
        ? saturate(max(max(F0.r, F0.g), F0.b) * (1.0 - roughness))
        : saturate(metallic * (1.0 - roughness));
    float materialReflectionMask = max(authoredReflectionMask, physicalReflectionMask);
    // glTF transmission affects only dielectric energy. Metals absorb transmitted light.
    float effectiveTransmission = transmission * (1.0 - metallic);
    float diffuseEnergyScale = useSpecularGlossiness
        ? saturate(1.0 - max(max(F0.r, F0.g), F0.b))
        : (1.0 - metallic);
    diffuseEnergyScale *= (1.0 - effectiveTransmission);
    float3 diffuseReflectance = albedo * diffuseEnergyScale;

    // Directional light (shadowed)
    // Cook-Torrance BRDF:
    // f_r = (kD * albedo / PI) + (D * F * G) / (4 * (N.V) * (N.L))
    // Lo += f_r * radiance * (N.L) * visibility
    float3 Ld = normalize(-u_dirDir.xyz);
    float3 H = normalize(V + Ld);
    float NdotV = saturate(dot(N, V));
    float NdotL = saturate(dot(N, Ld));
    const float sheenScaling = SheenBaseScaling(sheenColor, NdotV, sheenRoughness);
    float vis = ShadowVisibility(i.worldPos, N, Ld, NdotL);
    float contactVis = ComputeDirectionalContactShadow(i.worldPos, N, Ld);
    float3 Lo = 0.0;
    float directionalVisibility = (NdotL > 0.0) ? (vis * contactVis) : 0.0;
    float NdotH = saturate(dot(N, H));
    float VdotH = saturate(dot(V, H));
    float a = roughness * roughness;
    float D = DistributionGGX(NdotH, a);
    float Vis = V_SmithGGXCorrelated(NdotV, NdotL, roughness);
    // Iridescence (P9 9e), as in DeferredLighting_PS: strength / thickness / IOR in u_materialSpecularWorkflow.rgb.
    const float iridescence = IsIridescenceShading(u_materialSpecularWorkflow.w) ? saturate(u_materialSpecularWorkflow.r) : 0.0;
    const float3 iridescenceF = iridescence > 0.0
        ? IridescenceFresnel(NdotV, DecodeIridescenceIor(u_materialSpecularWorkflow.b),
                             DecodeIridescenceThickness(u_materialSpecularWorkflow.g), F0)
        : 0.0;
    float3 F = FresnelSchlick(VdotH, F0);
    const float3 Fdiffuse = IridescenceDiffuseFresnel(F, iridescenceF, iridescence);
    F = lerp(F, iridescenceF, iridescence);
    // Same multiple-scattering compensation as the IBL lobe (PBR_SpecularIbl.hlsli); matches
    // the deferred path so a surface does not change brightness between the two.
    const float3 specularEnergyCompensation = SpecularEnergyCompensation(F0, NdotV, roughness);
    const float DVis = anisotropy > 0.0
        ? AnisotropicSpecularDV(N, anisotropyT, V, Ld, H, NdotV, NdotL, NdotH, roughness, anisotropy)
        : D * Vis;
    float3 spec = DVis * F * specularEnergyCompensation;
    // Energy split: specular-glossiness limits diffuse by max(F0), while
    // metallic-roughness limits diffuse by (1-metallic).
    float3 kd = (1.0 - Fdiffuse);
    // Lambert diffuse: f_d = energy-limited diffuse reflectance / PI (Burley with `render.diffuse burley`)
    float3 diffuse = kd * diffuseReflectance / 3.14159265
                   * DiffuseLobeScale(NdotV, NdotL, VdotH, roughness, (int)(u_lightCounts.w + 0.5));
    float3 dirColor = u_dirColor.rgb * u_dirDir.w;
    // Micro-shadowing on top of shadow-map visibility (Chan 2018, adopted by Filament).
    float dirMicroShadow = ComputeMicroShadowing(NdotL, ao, u_debugParams.y);
    // Forward Subsurface (`render.sss` active; the deferred path blurs on screen instead): the diffuse N.L
    // becomes the pre-integrated ring term with the same Burley d as SubsurfaceBlur_PS.
    const bool forwardSubsurface = IsSubsurfaceShading(u_materialSpecularWorkflow.w) && u_subsurfaceParams.x > 0.5;
    const float3 subsurfaceD = forwardSubsurface
        ? SubsurfaceBurleyD(u_materialSpecularWorkflow.rgb, u_subsurfaceParams.y)
        : 0.0;
    if (forwardSubsurface) {
        // The shadow map is not gated by N.L here so the wrapped light past the terminator survives; the contact
        // shadow is, like the point and spot lights' (EvalPointLight).
        Lo += diffuse * PreintegratedSkinDiffuse(dot(N, Ld), subsurfaceD, curvatureRadius) * dirColor
            * vis * (NdotL > 0.0 ? contactVis : 1.0)
            + spec * NdotL * dirColor * directionalVisibility * dirMicroShadow;
    } else {
        // L.H equals V.H.
        const float3 sunResponse = SheenOverBase(ClearCoatOverBase((diffuse + spec) * NdotL, NdotH, VdotH, NdotL,
                                                                   clearCoat, clearCoatRoughness),
                                                 NdotH, NdotV, NdotL, sheenColor, sheenRoughness, sheenScaling);
        Lo += sunResponse * dirColor * directionalVisibility * dirMicroShadow;
    }

    // Point/spot direct lighting: identical math to the deferred path (DeferredLighting_PS.hlsl).
    // See PBR_DirectLighting.hlsli for the shared implementation.
    PbrSurface surf;
    surf.worldPos = i.worldPos;
    surf.N = N;
    surf.V = V;
    surf.diffuseReflectance = diffuseReflectance;
    surf.F0 = F0;
    surf.roughness = roughness;
    surf.a = a;
    surf.NdotV = NdotV;
    surf.ao = ao;
    surf.specularEnergyCompensation = specularEnergyCompensation;
    surf.subsurfaceD = subsurfaceD;
    surf.curvatureRadius = curvatureRadius;
    surf.clearCoat = clearCoat;
    surf.clearCoatRoughness = clearCoatRoughness;
    surf.sheenColor = sheenColor;
    surf.sheenRoughness = sheenRoughness;
    surf.sheenScaling = sheenScaling;
    surf.anisotropy = anisotropy;
    surf.anisotropyT = anisotropyT;
    surf.iridescence = iridescence;
    surf.iridescenceF = iridescenceF;
    Lo +=AccumulatePointLights(surf, u_debugParams.y);
    Lo += AccumulateSpotLights(surf, u_debugParams.y);

    float3 ambient = 0.03 * albedo * ao;
    float3 localReflection = 0.0;
    float reflectionWeight = 0.0;
    // AO-driven occlusion for indirect specular.
    //
    // Computed here, before the GI/IBL branches, because EvaluateSpecularIbl below is
    // called unconditionally -- it is outside both branches. This used to be assigned
    // only inside the `else if (u_iblParams.x > 0.5)` branch, so whenever GI was enabled
    // the value stayed at its 1.0 initialiser and IBL specular ignored occlusion entirely,
    // while indirect diffuse in the same pixel was still attenuated by the AO term.
    // That asymmetry made specular highlights read as "lit" inside occluded geometry.
    //
    // - Diffuse IBL uses linear AO.
    // - Specular AO is relaxed for metallic surfaces so they keep a visible
    //   reflection response instead of disappearing under occlusion, and folds in
    //   HorizonOcclusion so a mirror reflection vector pointing below the geometric
    //   surface does not sample the prefiltered cube (see PBR_BRDF.hlsli).
    float3 R = reflect(-V, N);
    float specularAo = ComputeSpecularOcclusion(ao, NdotV, roughness, metallic, R, N);
    // u_reflectionParams.zw is screen resolution (pixels), not a flag; it is always > 0.5
    // for any real viewport, so reflectionModeEnabled/materialReflectionMask are the only
    // real conditions gating this block.
    // How much indirect specular the reflection composite will add on top of SceneColor for
    // this pixel. The IBL specular below is faded out by it so the two do not stack.
    float reflectionCoverage = 0.0;
    if (reflectionModeEnabled && materialReflectionMask > 0.0) {
        float2 reflectionUv = saturate(i.position.xy / u_reflectionParams.zw);
        float4 reflectionSample = ReflectionTex.SampleLevel(LinearWrap, reflectionUv, 0);
        localReflection = reflectionSample.rgb;
        reflectionCoverage = ReflectionCoverage(reflectionSample.a, u_reflectionParams.y,
                                                materialReflectionMask, roughness);
        // SWRT reflections need the GBuffer produced by this lighting pass.
        // FinalLit receives them through the immediate reflection composite.
        reflectionWeight = 0.0;
    }
    float3 indirectDiffuse = 0.0;
    float3 indirectIrradiance = 0.0; // E/pi before albedo, for the sheen
    float3 fallbackSpecular = 0.0;
    // IBL contributes only diffuse/environment lighting here. Specular
    // reflections come from SSR/SWRT on materials that explicitly opt in.
    float3 Fibl = FresnelSchlick(saturate(dot(N, V)), F0);
    float3 kdIbl = (1.0 - IridescenceDiffuseFresnel(Fibl, iridescenceF, iridescence));
    const float3 specularF0 = lerp(F0, iridescenceF, iridescence); // as in DeferredLighting_PS
    // Anisotropic: bent normal for the environment lookup, as in DeferredLighting_PS.
    const float3 specularN = anisotropy > 0.0 ? AnisotropicBentNormal(N, anisotropyT, V, roughness, anisotropy) : N;
    // SA-2: with the sky ambient standing in for the diffuse (GI off, IBL 0), the sky specular
    // stands in for the IBL specular as well (as in DeferredLighting_PS).
    const bool skyAmbientCase = g_giEnabled <= 0.5 && !(u_iblParams.x > 0.5 && u_iblParams.y > 0.0);
    // Sky visibility of a finished GI probe bake (diffuse .x, specular .y), floored, as in DeferredLighting_PS.
    float2 skyVisibility = 1.0;
    if (skyAmbientCase && u_debugParams.w > 0.0 && (((int)(u_lightCounts.w + 0.5)) & 1024) != 0) {
        skyVisibility = lerp(u_runtimeAoParams.y, 1.0, GI_SampleProbeSkyVisibility(i.worldPos, N, N, reflect(-V, specularN)));
    }
    if (g_giEnabled > 0.5) {
        // Lambertian BRDF: outgoing radiance is E * albedo / PI. GI_SampleProbeGrid returns
        // irradiance E -- its SH is convolved with the cosine lobe (A0=PI, A1=2PI/3,
        // A2=PI/4) -- so the 1/PI still belongs here, exactly like the direct-light
        // diffuse term above. Without it the indirect diffuse is PI times too bright,
        // which reads as up-facing surfaces (floors, roofs) being blown out.
        float3 probeIrradiance = GI_SampleProbeGrid(i.worldPos, N);
        indirectIrradiance = probeIrradiance / 3.14159265;
        float3 diffuseGI = indirectIrradiance * diffuseReflectance;
        indirectDiffuse = kdIbl * diffuseGI * ao;
    } else if (u_iblParams.x > 0.5 && u_iblParams.y > 0.0) {
        // EvaluateDiffuseIrradianceFromSh returns irradiance E (same cosine-lobe
        // convolution as the probe SH) and needs the Lambert 1/PI. The prefiltered
        // cubemap instead stores a cosine-weighted average radiance (E/PI already),
        // so only the SH variant is divided here.
        float3 iblDiffuse = (u_iblParams.w > 0.5)
            ? EvaluateDiffuseIrradianceFromSh(N) / 3.14159265
            : IrradianceTex.Sample(LinearWrap, N).rgb;
        float3 diffuseIBL = iblDiffuse * diffuseReflectance;
        indirectIrradiance = iblDiffuse * u_iblParams.y;

        indirectDiffuse = kdIbl * diffuseIBL * ao * u_iblParams.y;
    } else if (u_debugParams.w > 0.0) {
        // Sky ambient, as in DeferredLighting_PS.
        indirectIrradiance = EvaluateDiffuseIrradianceFromSh(N) / 3.14159265 * u_debugParams.w * skyVisibility.x;
        indirectDiffuse = kdIbl * indirectIrradiance * diffuseReflectance * ao;
    }

    // Specular environment fallback used when SSR/SWRT has no reflection data at this
    // pixel (see reflectionWeight below). specularAo is the AO term already computed
    // above for the IBL specular response (relaxed for metals via SpecularOcclusion).
    // Scaled by (1 - coverage): the reflection composite pass adds the rest on top of
    // SceneColor. Without this the same indirect specular is counted twice on every
    // reflective surface -- the lighting pass wrote it in full and the composite added
    // its own with an additive blend.
    fallbackSpecular = (skyAmbientCase ? EvaluateSkyAmbientSpecular(specularN, V, specularF0, roughness,
                                                                    specularAo * skyVisibility.y)
                                       : EvaluateSpecularIbl(specularN, V, specularF0, roughness, specularAo)) *
                       (1.0 - reflectionCoverage);
    if (clearCoat > 0.0) {
        // Coat over the indirect light, as in DeferredLighting_PS (this pass has no reflection probes).
        const float coatFc = FresnelSchlick(NdotV, 0.04).x * clearCoat;
        const float coatOcclusion = ComputeSpecularOcclusion(ao, NdotV, clearCoatRoughness, 0.0, reflect(-V, N), N);
        const float3 coatSpecular = skyAmbientCase
            ? EvaluateSkyAmbientSpecular(N, V, 0.04, clearCoatRoughness, coatOcclusion * skyVisibility.y)
            : EvaluateSpecularIbl(N, V, 0.04, clearCoatRoughness, coatOcclusion);
        indirectDiffuse *= 1.0 - coatFc;
        fallbackSpecular = fallbackSpecular * (1.0 - coatFc) + coatSpecular * clearCoat;
    }
    if (any(sheenColor > 0.0)) {
        // Sheen over the indirect light with the diffuse irradiance, as in DeferredLighting_PS.
        indirectDiffuse *= sheenScaling;
        fallbackSpecular = fallbackSpecular * sheenScaling
                         + sheenColor * SheenAlbedo(NdotV, sheenRoughness) * indirectIrradiance * ao;
    }

    // Reflection hierarchy is independent from the IBL toggle:
    // - SWRT/SSR supply the reflected radiance when they have data.
    // - Misses stay black; Skybox/IBL is not used as reflected radiance.
    if (reflectionWeight > 0.0) {
        float3 reflectionFresnel = FresnelSchlick(saturate(NdotV), F0);
        float smoothness = 1.0 - roughness;
        float dielectricFloor = 0.20 * smoothness * smoothness;
        reflectionFresnel = lerp(
            max(reflectionFresnel, float3(dielectricFloor, dielectricFloor, dielectricFloor)),
            reflectionFresnel,
            saturate(metallic));
        float3 reflectionSpecular = localReflection * reflectionFresnel * specularAo;
        ambient = indirectDiffuse + lerp(fallbackSpecular, reflectionSpecular, saturate(reflectionWeight));
    } else {
        ambient = indirectDiffuse + fallbackSpecular;
    }
    // No constant ambient floor (it double-counted with IBL/GI), and emissive is self-lit so AO
    // must not darken it.
    float3 emissiveColor = u_materialEmissiveRoughness.rgb * EmissiveTex.Sample(LinearWrap, i.uv).rgb;
    float3 color = ambient + Lo + emissiveColor;
    float outputAlpha = materialAlpha;
    if (effectiveTransmission > 0.001) {
        // u_reflectionParams.zw is screen resolution (pixels), not a flag; the old
        // hasSceneColorCopy check built from it was always true for any real viewport,
        // so the scene-colour refraction sample below now runs unconditionally.
        // A thin film reflects more at some angles; what it reflects does not pass through.
        const float3 viewFresnel = IridescenceDiffuseFresnel(FresnelSchlick(NdotV, F0), iridescenceF, iridescence);
        const float transmissionWeight =
            effectiveTransmission * (1.0 - saturate(max(max(viewFresnel.r, viewFresnel.g), viewFresnel.b)));

        float2 screenUv = saturate(i.position.xy / u_reflectionParams.zw);
        float3 surfaceRadiance = color;
        float effectiveThickness = materialThickness;
        float backfaceDistance = TransparentBackfaceDistanceTex.SampleLevel(LinearWrap, screenUv, 0);
        if (backfaceDistance > vLen) {
            effectiveThickness = max(effectiveThickness, backfaceDistance - vLen);
        }
        const bool roughTransmission = (((int)(u_lightCounts.w + 0.5)) & 512) != 0;
        float3 transmittedRadiance;
        if (roughTransmission) {
            // Thin-walled (material thickness 0) never refracts, even where the backface distance adds absorption.
            const float refractThickness = materialThickness > 0.0 ? effectiveThickness : 0.0;
            transmittedRadiance = SampleRoughTransmission(i.worldPos, N, V, materialIor, refractThickness, roughness,
                                                          i.position.xy, max(u_reflectionParams.zw, 1.0)) * albedo;
        } else {
            float refractionScale = saturate(materialIor - 1.0) * 0.035 * (1.0 - roughness);
            float2 refractionUv = saturate(screenUv + N.xy * refractionScale);
            transmittedRadiance = ReflectionTex.SampleLevel(LinearWrap, refractionUv, 0).rgb * albedo;
        }
        if (effectiveThickness > 0.0) {
            float3 volumeTransmittance =
                pow(max(attenuationColor, float3(0.001, 0.001, 0.001)),
                    effectiveThickness / attenuationDistance);
            transmittedRadiance *= volumeTransmittance;
        }

        if (roughTransmission) {
            // The diffuse was already scaled by (1 - transmission) (diffuseEnergyScale); the transmitted light takes
            // that share, less what the surface reflects (glTF: mix(diffuse, transmission, factor) under the specular).
            color = surfaceRadiance + transmittedRadiance * transmissionWeight;
        } else {
            const float fresnelStrength = saturate(max(max(viewFresnel.r, viewFresnel.g), viewFresnel.b));
            const float surfaceVisibility = lerp(0.28, 1.0, fresnelStrength);
            const float3 visibleSurface = surfaceRadiance * surfaceVisibility;
            color = lerp(surfaceRadiance, transmittedRadiance + visibleSurface, transmissionWeight);
        }

        // Authored alpha is coverage/opacity. Transmission changes RGB by
        // sampling the scene behind the surface; it must not erase alpha again.
        outputAlpha = materialAlpha;
    }

    PSOutput o;
    o.albedo   = float4(saturate(albedo), materialAlpha);
    o.normal   = float4(N * 0.5 + 0.5, length(i.worldPos - u_cameraPos.xyz)); // W = linear camera distance for SWRT world-pos reconstruction
    // material.b carries raw authored AO, matching OpaqueGBuffer_PS.hlsl. Not the floored
    // `ao` and not runtimeAo: DeferredLighting_PS samples the runtime AO texture itself and
    // applies the MinOcclusion floor itself, so baking either in here would count it twice.
    o.material = float4(roughness, metallic, materialAo, materialReflectionMask);
    o.emissive = float4(emissiveColor, 0.0);

    const int debugMode = (int)(u_debugParams.x + 0.5);
    if (debugMode == 1) { // Albedo
        o.color = float4(saturate(albedo), 1.0);
        return o;
    }
    if (debugMode == 2) { // Normal
        o.color = float4(N * 0.5 + 0.5, 1.0);
        return o;
    }
    if (debugMode == 3) { // Roughness
        o.color = float4(roughness.xxx, 1.0);
        return o;
    }
    if (debugMode == 4) { // Metallic
        o.color = float4(metallic.xxx, 1.0);
        return o;
    }
    if (debugMode == 5) { // Ambient occlusion
        o.color = float4(ao.xxx, 1.0);
        return o;
    }
    if (debugMode == 6) { // Directional light visibility
        o.color = float4(directionalVisibility.xxx, 1.0);
        return o;
    }
    if (debugMode == 7) { // Emissive
        o.color = float4(emissiveColor, 1.0);
        return o;
    }
    if (debugMode == 8) { // Runtime AO raw
        o.color = float4(runtimeAo.xxx, 1.0);
        return o;
    }
    if (debugMode == 9) { // Runtime AO filtered
        o.color = float4(runtimeAo.xxx, 1.0);
        return o;
    }
    if (debugMode == 10) { // Directional light direction
        o.color = float4(Ld * 0.5 + 0.5, 1.0);
        return o;
    }
    if (debugMode == 11) { // Directional NdotL
        o.color = float4(NdotL.xxx, 1.0);
        return o;
    }
    if (debugMode == 16) { // Shadow cascade index
        o.color = float4(ShadowCascadeDebugColor(i.worldPos), 1.0);
        return o;
    }
    if (debugMode == 12) { // Reflection radiance
        float2 reflectionUv = saturate(i.position.xy / max(u_reflectionParams.zw, float2(1.0, 1.0)));
        float4 reflectionSample = ReflectionTex.SampleLevel(LinearWrap, reflectionUv, 0);
        o.color = float4(saturate(reflectionSample.rgb), 1.0);
        return o;
    }
    if (debugMode == 13) { // Reflection alpha / radiance confidence
        float2 reflectionUv = saturate(i.position.xy / max(u_reflectionParams.zw, float2(1.0, 1.0)));
        float reflectionAlpha = ReflectionTex.SampleLevel(LinearWrap, reflectionUv, 0).a;
        o.color = float4(saturate(reflectionAlpha).xxx, 1.0);
        return o;
    }
    if (debugMode == 14) { // SWRT reflection hit distance
        float2 reflectionUv = saturate(i.position.xy / max(u_reflectionParams.zw, float2(1.0, 1.0)));
        float hitDistance = ReflectionTex.SampleLevel(LinearWrap, reflectionUv, 0).r;
        o.color = float4(saturate(hitDistance).xxx, 1.0);
        return o;
    }
    if (debugMode == 15) { // SWRT reflection composite only
        o.color = float4(0.0, 0.0, 0.0, 1.0);
        return o;
    }

    o.color = float4(color, outputAlpha);
    return o;
}

// Single-target entry for the passes that bind SceneColor only (transparent, basic).
// Those PSOs used PSMain, whose five-target signature made the runtime warn that RTV
// slots 1-4 were unbound and silently discard those exports. Returning just the colour
// drops the dead GBuffer writes at the source; the compiler removes the work feeding them.
float4 PSMainColorOnly(PSInput i) : SV_TARGET0
{
    return PSMain(i).color;
}
