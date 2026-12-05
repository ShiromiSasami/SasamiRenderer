#ifndef SASAMI_PHONG_TESS_MESHLET_COMMON_HLSLI
#define SASAMI_PHONG_TESS_MESHLET_COMMON_HLSLI

// Phong tessellation on the mesh-shader pipeline (render.tessellation 2,
// ClusterDrawSubmitter::DrawPhongTessellation). Same surface as the hardware path
// (Tessellation_HS/DS/GS.hlsl), but the amplification shader decides the factors per input triangle
// and the mesh shader turns each surviving triangle into one meshlet of up to 8 x 8 = 64 triangles.
//
// Needs MeshShader_Common.hlsli and MeshShader_ClusterVertex.hlsli first. Bindings reuse the mesh-shader
// root signature: t1 = mesh vertex buffer (g_vertices), t2 = mesh index buffer (R32, read through
// g_clusterVertices), DrawCB (b1) model / inverseModel, clusterCount = triangle count.

static const uint kPhongTessMaxFactor = 8u; // PhongTessEdgeFactor's largest value

// Payload entry: x = triangle index, y = the three edge factors, one byte each. Edge i is the edge
// opposite corner i (the SV_TessFactor convention of Tessellation_HS.hlsl).
struct PhongTessPayload { uint2 entries[kAsGroupSize]; };

uint PhongTessIndex(uint i) { return g_clusterVertices[i]; }

#endif
