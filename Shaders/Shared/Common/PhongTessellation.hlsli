#ifndef SASAMI_PHONG_TESSELLATION_HLSLI
#define SASAMI_PHONG_TESSELLATION_HLSLI

// Reference: Boubekeur & Alexa, "Phong Tessellation", SIGGRAPH Asia 2008.
float3 PhongProject(float3 p, float3 pv, float3 nv)
{
    return p - dot(p - pv, nv) * nv;
}

// Strength of the Phong smoothing in [0,1].
// 0 = flat linear (no change); 1 = full projection onto tangent planes.
static const float kPhongAlpha = 0.65f;

// Distance LOD shared by the hardware tessellator (Tessellation_HS.hlsl) and the mesh-shader path
// (PhongTessMeshlet_AS.hlsl), so both cut the same triangles at the same distances.
//   LOD 0 (< 5 m)   : TessFactor = 8
//   LOD 1 (5-15 m)  : TessFactor = 2
//   LOD 2 (>= 15 m) : TessFactor = 0 (the patch is dropped, as any zero edge factor does in hardware)
static const float kPhongTessLodNear = 5.0f;
static const float kPhongTessLodFar  = 15.0f;

// Factor of one edge from the clip-space w (= view-space Z) of its midpoint.
float PhongTessEdgeFactor(float clipW)
{
    float depth = max(clipW, 0.001f);
    if (depth < kPhongTessLodNear) return 8.0f;
    if (depth < kPhongTessLodFar)  return 2.0f;
    return 0.0f;
}

// True when all three clip-space corners are behind the camera or outside the same side of the
// NDC frustum (10 % margin to avoid popping at the exact boundary).
bool IsPhongTessPatchOffscreen(float4 c0, float4 c1, float4 c2)
{
    if (c0.w <= 0.0f && c1.w <= 0.0f && c2.w <= 0.0f)
        return true;

    const float kMargin = 1.1f;
    float3 x = float3(c0.x / max(c0.w, 0.001f),
                      c1.x / max(c1.w, 0.001f),
                      c2.x / max(c2.w, 0.001f));
    float3 y = float3(c0.y / max(c0.w, 0.001f),
                      c1.y / max(c1.w, 0.001f),
                      c2.y / max(c2.w, 0.001f));

    if (all(x < -kMargin) || all(x > kMargin)) return true;
    if (all(y < -kMargin) || all(y > kMargin)) return true;

    return false;
}

#endif // SASAMI_PHONG_TESSELLATION_HLSLI
