#ifndef SASAMI_PBR_AREA_LIGHT_HLSLI
#define SASAMI_PBR_AREA_LIGHT_HLSLI

// Rect and tube area lights with linearly transformed cosines (task 20261030-todo045 P3).
//   Heitz, Dupuy, Hill & Neubelt 2016, "Real-Time Polygonal-Light Shading with Linearly Transformed Cosines"
//   Heitz & Hill 2017, "Real-Time Line- and Disk-Light Shading with Linearly Transformed Cosines"
// The GGX tables are the authors' fitted ones (Libraries/ltc, BSD-style licence; cite the paper).
// .claude/scenarios/area-light-ltc-math.py mirrors this file in numpy and checks it against brute-force integrals.
//
// No shadows and no (1 - F) on the diffuse term. DX12 deferred only for now (DeferredLighting_PS); the forward
// path and the native backends do not shade area lights.
//
// Requires before this header: LightCB.hlsli (u_areaLightParams), PBR_DirectLighting.hlsli (PbrSurface),
//   StructuredBuffer<AreaLight> u_areaLights;  StructuredBuffer<float4> u_ltcTable;
// u_ltcTable holds table 1 (64 x 64 inverse-matrix entries m00, m20, m02, m22) then table 2 (magnitude, Fresnel,
// unused, horizon-clipped sphere form factor), row t = sqrt(1 - NdotV), column = perceptual roughness.
#include "Raster/Lighting/PBR/PBR_LightTypes.hlsli"

static const uint LTC_SIZE = 64;
static const float LTC_PI = 3.14159265;

// Bilinear fetch, texel centres at u, v = 0 and 1 (same as bilinear() in the math scenario).
float4 LtcFetch(uint tableIndex, float2 uv)
{
    const float2 xy = saturate(uv) * (LTC_SIZE - 1);
    const uint2 p0 = (uint2)floor(xy);
    const uint2 p1 = min(p0 + 1, LTC_SIZE - 1);
    const float2 f = xy - (float2)p0;
    const uint base = tableIndex * LTC_SIZE * LTC_SIZE;
    const float4 top = lerp(u_ltcTable[base + p0.y * LTC_SIZE + p0.x], u_ltcTable[base + p0.y * LTC_SIZE + p1.x], f.x);
    const float4 bottom = lerp(u_ltcTable[base + p1.y * LTC_SIZE + p0.x], u_ltcTable[base + p1.y * LTC_SIZE + p1.x], f.x);
    return lerp(top, bottom, f.y);
}

// Orthonormal frame around N with T1 in the (N, V) plane (rows: T1, T2, N).
float3x3 LtcBasis(float3 N, float3 V)
{
    float3 t = V - N * dot(V, N);
    if (dot(t, t) < 1e-8) {
        t = (abs(N.x) < 0.9) ? float3(1.0, 0.0, 0.0) : float3(0.0, 1.0, 0.0);
        t -= N * dot(t, N);
    }
    const float3 T1 = normalize(t);
    const float3 T2 = cross(N, T1);
    return float3x3(T1, T2, N);
}

float3 LtcIntegrateEdge(float3 v1, float3 v2)
{
    const float x = dot(v1, v2);
    const float y = abs(x);
    const float a = 0.8543985 + (0.4965155 + 0.0145206 * y) * y;
    const float b = 3.4175940 + (4.1616724 + y) * y;
    const float v = a / b;
    const float thetaSinTheta = (x > 0.0) ? v : 0.5 * rsqrt(max(1.0 - x * x, 1e-7)) - v;
    return cross(v1, v2) * thetaSinTheta;
}

// Integral of the cosine lobe transformed by M over the rect (centre c, half axes ex / ey, emitting side
// cross(ex, ey)); horizon clipping through the sphere form factor in table 2 .w.
float LtcRect(float3x3 M, float3 P, float3 c, float3 ex, float3 ey, bool twoSided)
{
    const float3 p0 = c - ex - ey;
    const float3 L0 = normalize(mul(M, p0 - P));
    const float3 L1 = normalize(mul(M, c + ex - ey - P));
    const float3 L2 = normalize(mul(M, c + ex + ey - P));
    const float3 L3 = normalize(mul(M, c - ex + ey - P));
    const float3 vsum = LtcIntegrateEdge(L0, L1) + LtcIntegrateEdge(L1, L2) + LtcIntegrateEdge(L2, L3) +
                        LtcIntegrateEdge(L3, L0);
    const float len = length(vsum);
    if (len < 1e-7) {
        return 0.0;
    }
    const bool front = dot(P - p0, cross(ex, ey)) > 0.0;
    if (!front && !twoSided) {
        return 0.0;
    }
    float z = vsum.z / len;
    if (front) {
        z = -z;
    }
    return len * LtcFetch(1, float2(z * 0.5 + 0.5, len)).w;
}

float LtcLineFpo(float d, float l)
{
    return l / (d * (d * d + l * l)) + atan(l / d) / (d * d);
}

float LtcLineFwt(float d, float l)
{
    return l * l / (d * (d * d + l * l));
}

// Heitz & Hill 2017 line integral of the clamped cosine, p1 / p2 already in the cosine's space.
float LtcLineIntegral(float3 p1, float3 p2, float minDistance)
{
    if (p1.z <= 0.0 && p2.z <= 0.0) {
        return 0.0;
    }
    if (p1.z < 0.0) {
        p1 = (p1 * p2.z - p2 * p1.z) / (p2.z - p1.z);
    }
    if (p2.z < 0.0) {
        p2 = (-p1 * p2.z + p2 * p1.z) / (-p2.z + p1.z);
    }
    const float3 wt = normalize(p2 - p1);
    const float l1 = dot(p1, wt);
    const float l2 = dot(p2, wt);
    const float3 po = p1 - l1 * wt;
    const float d = max(length(po), minDistance);
    return ((LtcLineFpo(d, l2) - LtcLineFpo(d, l1)) * po.z + (LtcLineFwt(d, l2) - LtcLineFwt(d, l1)) * wt.z) / LTC_PI;
}

// Tube a-b of the given radius: line integral x the strip width (2 r) after the transform M.
float LtcTube(float3x3 M, float3 P, float3 a, float3 b, float radius, float minDistance)
{
    const float3 o = cross(a - P, b - P);
    if (dot(o, o) < 1e-12) {
        return 0.0;
    }
    const float3 ortho = normalize(o);
    // |M^-T ortho| from the cofactors of M (columns c0..c2).
    const float3x3 Mt = transpose(M);
    const float3 c0 = Mt[0];
    const float3 c1 = Mt[1];
    const float3 c2 = Mt[2];
    const float det = dot(c0, cross(c1, c2));
    const float3 mit = (cross(c1, c2) * ortho.x + cross(c2, c0) * ortho.y + cross(c0, c1) * ortho.z) / det;
    const float width = rsqrt(max(dot(mit, mit), 1e-12));
    return radius * width * LtcLineIntegral(mul(M, a - P), mul(M, b - P), minDistance);
}

float3 AccumulateAreaLights(PbrSurface s)
{
    const uint count = (uint)u_areaLightParams.x;
    if (count == 0) {
        return 0.0;
    }
    const float2 uv = float2(s.roughness, sqrt(1.0 - saturate(s.NdotV)));
    const float4 t1 = LtcFetch(0, uv);
    const float4 t2 = LtcFetch(1, uv);
    const float3x3 basis = LtcBasis(s.N, s.V);
    const float3x3 Minv = float3x3(t1.x, 0.0, t1.z,
                                   0.0,  1.0, 0.0,
                                   t1.y, 0.0, t1.w);
    const float3x3 Mspec = mul(Minv, basis);
    const float3 specScale = (s.F0 * t2.x + (1.0 - s.F0) * t2.y) * s.specularEnergyCompensation;

    float3 Lo = 0.0;
    for (uint i = 0; i < count; ++i) {
        const AreaLight al = u_areaLights[i];
        const float3 radiance = al.colorIntensity.rgb * al.colorIntensity.w;
        float diffuse;
        float specular;
        if (al.centerShape.w > 1.5) {
            const float3 a = al.centerShape.xyz - al.axisX.xyz;
            const float3 b = al.centerShape.xyz + al.axisX.xyz;
            const float radius = al.axisX.w;
            diffuse = LtcTube(basis, s.worldPos, a, b, radius, radius);
            specular = LtcTube(Mspec, s.worldPos, a, b, radius, 1e-4);
        } else {
            const bool twoSided = al.centerShape.w > 0.5;
            diffuse = LtcRect(basis, s.worldPos, al.centerShape.xyz, al.axisX.xyz, al.axisY.xyz, twoSided);
            specular = LtcRect(Mspec, s.worldPos, al.centerShape.xyz, al.axisX.xyz, al.axisY.xyz, twoSided);
        }
        Lo += radiance * (s.diffuseReflectance * max(diffuse, 0.0) + specScale * max(specular, 0.0));
    }
    return Lo;
}

#endif // SASAMI_PBR_AREA_LIGHT_HLSLI
