#ifndef SASAMI_PBR_IBL_HLSLI
#define SASAMI_PBR_IBL_HLSLI

float3 EvaluateDiffuseIrradianceFromSh(float3 n)
{
    const float x = n.x;
    const float y = n.y;
    const float z = n.z;

    // Real SH basis (L2), multiplied by cosine-kernel convolution factor per band.
    const float b0 = 0.282095 * 3.14159265;
    const float b1 = (0.488603 * y) * 2.09439510;
    const float b2 = (0.488603 * z) * 2.09439510;
    const float b3 = (0.488603 * x) * 2.09439510;
    const float b4 = (1.092548 * x * y) * 0.78539816;
    const float b5 = (1.092548 * y * z) * 0.78539816;
    const float b6 = (0.315392 * (3.0 * z * z - 1.0)) * 0.78539816;
    const float b7 = (1.092548 * x * z) * 0.78539816;
    const float b8 = (0.546274 * (x * x - y * y)) * 0.78539816;

    float3 irradiance =
        u_diffuseSh[0].rgb * b0 +
        u_diffuseSh[1].rgb * b1 +
        u_diffuseSh[2].rgb * b2 +
        u_diffuseSh[3].rgb * b3 +
        u_diffuseSh[4].rgb * b4 +
        u_diffuseSh[5].rgb * b5 +
        u_diffuseSh[6].rgb * b6 +
        u_diffuseSh[7].rgb * b7 +
        u_diffuseSh[8].rgb * b8;

    return max(irradiance, 0.0);
}

// EnvBRDFApprox: Karis 2014, "Physically Based Shading on Mobile". Stands in for the split-sum LUT,
// which is only loaded together with an environment IBL (reflection probes, sky specular).
float3 EnvBrdfApprox(float3 F0, float roughness, float NdotV)
{
    const float4 c0 = float4(-1.0, -0.0275, -0.572, 0.022);
    const float4 c1 = float4(1.0, 0.0425, 1.04, -0.04);
    const float4 r = roughness * c0 + c1;
    const float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;
    const float2 AB = float2(-1.04, 1.04) * a004 + r.zw;
    return F0 * AB.x + AB.y;
}

// SA-2 sky specular: the environment specular for the sky-ambient case (GI off, IBL 0; the callers
// check that). The radiance along R is the same L2 SH the sky ambient uses, cosine-convolved, i.e. a
// prefilter for roughness ~1: smooth surfaces get a blurred sky, not a mirror (an approximation;
// L2 SH cannot hold a sharp lobe). Scaled by the sky-ambient intensity, like the diffuse term.
// Off when the intensity is 0 or LightCB lightCounts[3] bit 4 (`render.skyambient spec=0`) is clear.
float3 EvaluateSkyAmbientSpecular(float3 N, float3 V, float3 F0, float roughness, float specularOcclusion)
{
    if (u_debugParams.w <= 0.0 || (((int)(u_lightCounts.w + 0.5)) & 4) == 0) {
        return (float3)0;
    }
    const float3 R = reflect(-V, N);
    const float3 radiance = EvaluateDiffuseIrradianceFromSh(R) / 3.14159265;
    return radiance * EnvBrdfApprox(F0, roughness, saturate(dot(N, V))) * specularOcclusion * u_debugParams.w;
}

#endif // SASAMI_PBR_IBL_HLSLI
