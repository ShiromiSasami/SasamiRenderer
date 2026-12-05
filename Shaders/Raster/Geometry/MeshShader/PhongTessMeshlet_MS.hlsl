// PhongTessMeshlet_MS.hlsl - Mesh shader of the mesh-shader Phong tessellation (render.tessellation 2).
// One group per triangle chosen by PhongTessMeshlet_AS. The triangle is cut into N x N sub-triangles
// on a uniform barycentric lattice, N = the largest of its three edge factors, and every lattice point
// is moved onto the Phong surface (Tessellation_DS.hlsl). An edge whose own factor f is below N keeps
// only f segments: its extra lattice points are put on the straight line between the f-grid points,
// so the neighbour, which gets the same f for that edge, sees the same edge. Factors are powers of
// two, so the f-grid points are lattice points of this triangle too.
// Each sub-triangle writes its own three vertices so the face-normal blend of Tessellation_GS.hlsl
// can be applied per face. Outputs the PSInput of MeshShaderGBuffer_PS (clusterInfo: x = source
// triangle, y = N; render.clusterdebug 1 colours source triangles, 2 colours the factor).

#include "Raster/Geometry/MeshShader/MeshShader_Common.hlsli"
#include "Raster/Geometry/MeshShader/MeshShader_ClusterVertex.hlsli"
#include "Raster/Geometry/MeshShader/PhongTessMeshlet_Common.hlsli"
#include "Shared/Common/PhongTessellation.hlsli"

static const uint kMaxTriangles = kPhongTessMaxFactor * kPhongTessMaxFactor; // 64
static const uint kMaxVertices  = 3u * kMaxTriangles;                         // 192

// Tessellation_GS.hlsl's kGeometricNormalBlend.
static const float kGeometricNormalBlend = 0.3f;

static uint   s_index[3];
static float3 s_p[3];
static float3 s_n[3];
static float2 s_uv[3];
static float4 s_color[3];

// Phong surface point (Tessellation_DS.hlsl) at barycentric b. precise keeps a point on a shared
// edge bit-equal between the two triangles: the corner terms are summed in a different order there,
// but the third weight is exactly 0, so only fused multiply-adds could make the results differ.
float3 PhongSurface(float3 b)
{
    precise float3 lin   = s_p[0] * b.x + s_p[1] * b.y + s_p[2] * b.z;
    precise float3 phong = PhongProject(lin, s_p[0], s_n[0]) * b.x +
                           PhongProject(lin, s_p[1], s_n[1]) * b.y +
                           PhongProject(lin, s_p[2], s_n[2]) * b.z;
    precise float3 pos   = lerp(lin, phong, kPhongAlpha);
    return pos;
}

// Point 'along' / n of the way from corner a to corner b with the edge kept at f segments. The edge
// is walked from its lower vertex index so both triangles that share it interpolate the same way.
float3 PhongEdgePoint(uint a, uint b, uint along, uint n, uint f)
{
    if (s_index[a] > s_index[b])
    {
        uint t = a; a = b; b = t;
        along = n - along;
    }
    uint ratio = n / f;
    uint a0    = (along / ratio) * ratio;
    float3 w0 = 0.0f;
    w0[a] = float(n - a0) / float(n);
    w0[b] = float(a0) / float(n);
    precise float3 h0 = PhongSurface(w0);
    if (a0 == along)
    {
        return h0;
    }
    float3 w1 = 0.0f;
    w1[a] = float(n - a0 - ratio) / float(n);
    w1[b] = float(a0 + ratio) / float(n);
    precise float3 h1 = PhongSurface(w1);
    precise float3 pos = lerp(h0, h1, float(along - a0) / float(ratio));
    return pos;
}

// Lattice point (row r, column c): barycentrics ((n - r), (r - c), c) / n, so row 0 is corner 0, and
// row n runs from corner 1 (c = 0) to corner 2 (c = n).
PSInput LatticeVertex(uint r, uint c, uint n, uint3 f)
{
    float3 b = float3(float(n - r), float(r - c), float(c)) / float(n);

    float3 pos;
    if (r == n)      pos = PhongEdgePoint(1u, 2u, c, n, f.x); // edge 0, opposite corner 0
    else if (c == r) pos = PhongEdgePoint(0u, 2u, r, n, f.y); // edge 1, opposite corner 1
    else if (c == 0) pos = PhongEdgePoint(0u, 1u, r, n, f.z); // edge 2, opposite corner 2
    else             pos = PhongSurface(b);

    float3 nor = normalize(s_n[0] * b.x + s_n[1] * b.y + s_n[2] * b.z);
    float4 worldPos4 = mul(float4(pos, 1.0f), g_draw.model);

    PSInput o;
    o.position    = mul(worldPos4, g_viewProj);
    o.worldPos    = worldPos4.xyz;
    // Same normal transform as MakeVertex (MeshShader_ClusterVertex.hlsli).
    o.worldN      = normalize(mul((float3x3)g_draw.inverseModel, nor));
    o.color       = s_color[0] * b.x + s_color[1] * b.y + s_color[2] * b.z;
    o.uv          = s_uv[0] * b.x + s_uv[1] * b.y + s_uv[2] * b.z;
    o.lightPos    = float4(0.0f, 0.0f, 0.0f, 1.0f);
    o.clusterInfo = uint2(0u, 0u);
    return o;
}

[numthreads(kMaxTriangles, 1, 1)]
[outputtopology("triangle")]
void MS_PhongTessMeshlet(
    uint             gtid : SV_GroupThreadID,
    uint             gid  : SV_GroupID,
    in  payload      PhongTessPayload inPayload,
    out vertices     PSInput outVerts[kMaxVertices],
    out indices      uint3   outPrims[kMaxTriangles])
{
    uint2 entry    = inPayload.entries[gid];
    uint  srcTri   = entry.x;
    uint3 f        = uint3(entry.y & 0xFFu, (entry.y >> 8) & 0xFFu, (entry.y >> 16) & 0xFFu);
    uint  n        = max(f.x, max(f.y, f.z));
    uint  triCount = n * n;

    [unroll]
    for (uint i = 0u; i < 3u; ++i)
    {
        s_index[i] = PhongTessIndex(srcTri * 3u + i);
        Vertex v   = g_vertices[s_index[i]];
        s_p[i]     = v.position;
        s_n[i]     = normalize(v.normal);
        s_uv[i]    = v.uv;
        s_color[i] = v.color;
    }

    SetMeshOutputCounts(3u * triCount, triCount);

    if (gtid < triCount)
    {
        // Row r holds sub-triangles [r^2, (r + 1)^2): even ones point up (towards row r + 1 with two
        // corners), odd ones down. Both keep the winding of the source triangle.
        uint r = (uint)sqrt((float)gtid);
        while (r * r > gtid) --r;
        while ((r + 1u) * (r + 1u) <= gtid) ++r;
        uint j = gtid - r * r;
        uint c = j >> 1;

        PSInput v[3];
        if ((j & 1u) == 0u)
        {
            v[0] = LatticeVertex(r,      c,      n, f);
            v[1] = LatticeVertex(r + 1u, c,      n, f);
            v[2] = LatticeVertex(r + 1u, c + 1u, n, f);
        }
        else
        {
            v[0] = LatticeVertex(r,      c,      n, f);
            v[1] = LatticeVertex(r + 1u, c + 1u, n, f);
            v[2] = LatticeVertex(r,      c + 1u, n, f);
        }

        // Tessellation_GS.hlsl: blend the smooth normal towards the face normal of the curved triangle.
        float3 faceNorm = cross(v[1].worldPos - v[0].worldPos, v[2].worldPos - v[0].worldPos);
        float  faceLen  = length(faceNorm);
        if (faceLen >= 1e-7f)
        {
            faceNorm /= faceLen;
            if (dot(faceNorm, v[0].worldN + v[1].worldN + v[2].worldN) < 0.0f)
                faceNorm = -faceNorm;
            [unroll]
            for (uint k = 0u; k < 3u; ++k)
                v[k].worldN = normalize(lerp(v[k].worldN, faceNorm, kGeometricNormalBlend));
        }

        [unroll]
        for (uint k = 0u; k < 3u; ++k)
        {
            v[k].clusterInfo = uint2(srcTri, n);
            outVerts[gtid * 3u + k] = v[k];
        }
        outPrims[gtid] = uint3(gtid * 3u, gtid * 3u + 1u, gtid * 3u + 2u);
    }
}
