Texture2D tex0 : register(t0);
Texture2DArray shadowMap : register(t1);
SamplerState samp0 : register(s0);

#include "Basic_Types.hlsli"

StructuredBuffer<PointLight> u_pointLights : register(t2);
StructuredBuffer<SpotLight> u_spotLights : register(t3);

cbuffer CameraCB : register(b0)
{
    row_major float4x4 u_mvp;
    row_major float4x4 u_world;
}


#include "Shared/Common/LightCB.hlsli"
#include "Shared/Common/PunctualLightFalloff.hlsli"
#include "Basic_Transform.hlsli"

PSInput VSMain(VSInput input)
{
    PSInput output;
    const float3x3 worldToObject = ComputeWorldToObject3x3();
    float4 worldPos = mul(float4(input.position, 1.0f), u_world);
    output.position = mul(float4(input.position, 1.0f), u_mvp);
    output.normal = normalize(mul(worldToObject, input.normal));
    output.color = input.color;
    output.uv = input.uv;
    output.lightPos = mul(worldPos, u_lightVP[0]);
    output.worldPos = worldPos.xyz;
    return output;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    float4 texColor = tex0.Sample(samp0, input.uv);
    // Fallback: if no texture/alpha, render vertex color
    float4 base = (texColor.a > 0.001f)
        ? float4(texColor.rgb, texColor.a)
        : float4(1.0f, 1.0f, 1.0f, 1.0f);

    // Shadow sampling (manual 2x2 PCF):
    // Reverse-Z (near = 1.0, far = 0.0): the caster occludes the receiver when the
    // caster is nearer, i.e. shadowDepth <= receiverDepth, so bias is added rather
    // than subtracted from the receiver depth before the comparison.
    // visibility = (1 / 4) * sum_{kernel} step(shadowDepth <= receiverDepth + bias)
    float3 sc = input.lightPos.xyz / max(input.lightPos.w, 1e-6);
    float2 suv = float2(sc.x * 0.5 + 0.5, -sc.y * 0.5 + 0.5);  // NDC->UV (Y flipped: D3D NDC+1 = texture row 0)
    float  sdepth = sc.z;             // Reverse-Z NDC z is [0,1] with near = 1.0, far = 0.0
    float bias = 0.0005;
    float visibility = 1.0;
    if (all(suv >= 0.0) && all(suv <= 1.0)) {
        float2 texel = max(u_shadowParams.xy, float2(1e-5, 1e-5)) * u_shadowCascadeAtlasInfo[0].y;
        float acc = 0.0;
        [unroll]
        for (int dy = 0; dy < 2; ++dy) {
            [unroll]
            for (int dx = 0; dx < 2; ++dx) {
                float2 uv = suv + float2(dx, dy) * texel;
                float sd = shadowMap.SampleLevel(samp0, ShadowCascadeTexCoord(uv, 0), 0).r;
                // Reverse-Z: larger depth = nearer to the light, so biasing the receiver
                // toward the light (reducing shadow acne) means adding bias, and the lit
                // test flips from "receiver <= caster" to "receiver >= caster".
                acc += (sdepth + bias >= sd) ? 1.0 : 0.0;
            }
        }
        visibility = acc * 0.25;
    }

    float3 N = normalize(input.normal);
    float3 L = normalize(-u_dirDir.xyz); // direction to light
    // Lambert diffuse:
    // L_o = max(N.L, 0) * lightIntensity * visibility
    float diffuse = saturate(dot(N, L)) * visibility * u_dirDir.w;

    float pointLightTerm = 0.0;
    int pointCount = (int)u_lightCounts.x;
    for (int pointIndex = 0; pointIndex < pointCount; ++pointIndex) {
        PointLight pl = u_pointLights[pointIndex];
        float4 posRange = pl.posRange;
        float4 colInt = pl.colorIntensity;
        float3 toL = posRange.xyz - input.worldPos;
        float dist = length(toL);
        if (dist < posRange.w && dist > 1e-4 && colInt.w > 0.0) {
            float3 Lp = toL / dist;
            // Distance attenuation: selectable falloff curve (u_debugParams.z).
            float atten = PunctualLightFalloff(dist, posRange.w, (uint)u_debugParams.z);
            pointLightTerm += saturate(dot(N, Lp)) * colInt.w * atten;
        }
    }

    float spotLightTerm = 0.0;
    int spotCount = (int)u_lightCounts.y;
    for (int spotIndex = 0; spotIndex < spotCount; ++spotIndex) {
        SpotLight sl = u_spotLights[spotIndex];
        float4 posRange = sl.posRange;
        float4 dirInner = sl.dirCosInner;
        float4 colInt = sl.colorIntensity;
        float4 params = sl.params;
        float3 toL = posRange.xyz - input.worldPos;
        float dist = length(toL);
        if (dist < posRange.w && dist > 1e-4 && colInt.w > 0.0) {
            float3 Ls = toL / dist;
            float cosTheta = dot(normalize(-Ls), normalize(dirInner.xyz));
            // Spot cone falloff:
            // spotFactor = smoothstep(cosOuter, cosInner, cosTheta)
            float spotFactor = smoothstep(params.x, dirInner.w, cosTheta);
            float atten = PunctualLightFalloff(dist, posRange.w, (uint)u_debugParams.z);
            spotLightTerm += saturate(dot(N, Ls)) * colInt.w * atten * spotFactor;
        }
    }

    float ambient = 0.2;
    // Final non-PBR shading sum:
    // shade = saturate(ambient + directional + point + spot)
    float shade = saturate(ambient + diffuse + pointLightTerm + spotLightTerm);
    return base * input.color * shade;
}
