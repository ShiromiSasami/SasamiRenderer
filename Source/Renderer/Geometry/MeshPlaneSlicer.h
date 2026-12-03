#pragma once

#include "Renderer/Structures/Mesh.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer::Geometry
{
    // Points p with dot(normal, p) == distance lie on the plane; dot(normal, p) > distance is the
    // positive side. normal need not be unit length (it is normalized inside).
    struct SlicePlane
    {
        float normal[3] = { 0.0f, 1.0f, 0.0f };
        float distance = 0.0f;
    };

    struct MeshSliceSettings
    {
        // Close each side's cut with cap polygons (needs a closed, consistently wound surface; open
        // chains are skipped and counted).
        bool caps = true;
        // Cap uv = plane coordinates in mesh units * capUvScale.
        float capUvScale = 1.0f;
        // Vertices within this distance of the plane count as on it. <= 0: 1e-6 of the mesh's AABB diagonal.
        float planeEpsilon = 0.0f;
    };

    struct MeshSliceStats
    {
        uint32_t cutTriangles = 0;   // source triangles split by the plane
        uint32_t capLoops = 0;       // closed outer loops capped (both sides)
        uint32_t capHoles = 0;       // inner loops bridged into an outer loop (both sides)
        uint32_t capTriangles = 0;   // cap triangles emitted (both sides)
        uint32_t openChains = 0;     // cut chain fragments that did not close (open / non-manifold surface)
        uint32_t orphanHoles = 0;    // inner loops with no outer loop around them (not capped)
        uint32_t forcedEars = 0;     // ear clipping found no valid ear and clipped one anyway
    };

    // Each side's surface (source winding kept) and its cap. Caps are separate meshes so the caller
    // can merge them or give them their own material; they are empty when caps are off or nothing closed.
    struct MeshSliceResult
    {
        Mesh positive;
        Mesh negative;
        Mesh positiveCap;   // normal = -plane normal (faces into the cut)
        Mesh negativeCap;   // normal = +plane normal
        // Per vertex of positive / negative: 1 when it lies on the plane (cut points and snapped vertices).
        std::vector<uint8_t> positiveOnPlane;
        std::vector<uint8_t> negativeOnPlane;
        MeshSliceStats stats;
    };

    // One side's output of SliceMesh, for capping several meshes together.
    struct SliceCapPart
    {
        const Mesh* mesh = nullptr;
        const std::vector<uint8_t>* onPlane = nullptr;
    };

    // A Mesh constructed empty (Mesh() is a unit quad).
    Mesh MakeEmptyMesh();
    // Appends src's triangles (indexed or not) to dst as indexed triangles.
    void AppendMesh(Mesh& dst, const Mesh& src);

    // CPU plane cut of a triangle list (indices, or the vertex order when there are none).
    // Triangles that cross the plane are clipped (Sutherland & Hodgman 1974 on one triangle); the new
    // edge vertices interpolate every attribute and are shared by both triangles of an edge, and their
    // position depends only on the two endpoint positions, so UV/normal seam duplicates cut to the
    // same point. Triangles lying in the plane go to the side their summed vertex normals point away from (positive when those are zero).
    // Caps: per side, the directed on-plane edges that do not cancel against a reverse edge
    // (matched by exact position) are chained into loops; loops with the larger loop's orientation are
    // outer, the others holes, bridged into the smallest outer loop that contains them and ear-clipped
    // (Eberly, "Triangulation by Ear Clipping", 2008). Cap triangles follow the reversed boundary, so
    // their winding continues the source surface's winding whatever that convention is.
    // Returns false when the input has no triangles.
    bool SliceMesh(const Mesh& mesh, const SlicePlane& plane, const MeshSliceSettings& settings, MeshSliceResult& out);

    // The cap step of SliceMesh over several meshes of one side at once (a closed object split into meshes
    // by material: no mesh is closed alone). On-plane edges cancel across parts by exact position.
    // Appends to outCap; positiveSide picks the cap normal (-plane normal for the positive side).
    void BuildSliceCap(const std::vector<SliceCapPart>& parts, const SlicePlane& plane, bool positiveSide,
                       const MeshSliceSettings& settings, Mesh& outCap, MeshSliceStats& stats);

    // One directed boundary edge of a surface's open side, in the surface's winding.
    struct CapBoundaryEdge
    {
        float from[3] = { 0.0f, 0.0f, 0.0f };
        float to[3] = { 0.0f, 0.0f, 0.0f };
    };

    // The cap step of BuildSliceCap from a given edge list (all edges in one plane): reverse pairs cancel by
    // exact position, the rest are chained, bridged and ear-clipped as there. Cap vertex normals are
    // planeNormal * capNormalSign; epsilon is the length tolerance (its square is the area tolerance).
    void BuildPlanarCap(const std::vector<CapBoundaryEdge>& edges, const float planeNormal[3], float capNormalSign,
                        float capUvScale, float epsilon, Mesh& outCap, MeshSliceStats& stats);

    // Signed volume of a closed triangle list (sum of origin tetrahedra; sign follows the winding).
    double SignedMeshVolume(const Mesh& mesh);
    // Directed edges (by exact position) without a reverse partner; 0 for a closed, consistently wound surface.
    uint32_t CountOpenEdges(const Mesh& mesh);
}

namespace SasamiEngine { using namespace Renderer; }
