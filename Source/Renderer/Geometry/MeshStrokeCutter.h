#pragma once

#include "Renderer/Geometry/MeshPlaneSlicer.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer::Geometry
{
    // The cutting surface of a stroke drawn on a view, extruded away from the eye ("cookie cutter"):
    // every point eye + (right * x + up * y + forward) * s, s > 0, for (x, y) on a closed polygon in
    // image-plane units (for a camera with unit vectors, x = tan of the angle off forward along right).
    // The vectors need not be unit or orthogonal (a model transform may scale them), only independent.
    // Each polygon edge sweeps a planar wedge through the eye, so the surface is a generalized cone.
    struct StrokeCutter
    {
        float eye[3] = { 0.0f, 0.0f, 0.0f };
        float right[3] = { 1.0f, 0.0f, 0.0f };
        float up[3] = { 0.0f, 1.0f, 0.0f };
        float forward[3] = { 0.0f, 0.0f, 1.0f };
        std::vector<float> points;  // x0, y0, x1, y1, ...; the last point joins the first
    };

    struct StrokeCutSettings
    {
        bool caps = true;
        float capUvScale = 1.0f;
    };

    struct StrokeCutStats
    {
        MeshSliceStats cut;            // cutTriangles = source triangles split by the surface; caps as for planes
        uint32_t pierces = 0;          // places where a polygon corner's ray passes through a triangle
        uint32_t failedTriangles = 0;  // crossings did not form chains (numerical): kept whole, sorted by centroid
        uint32_t oddRays = 0;          // corner rays with an odd number of hits (open surface, eye inside): caps stay open there
        uint32_t behindTriangles = 0;  // triangles behind the eye (always outside)
    };

    struct StrokeCutResult
    {
        std::vector<Mesh> inside;   // per input mesh: the part inside the cone (source winding kept)
        std::vector<Mesh> outside;  // per input mesh: the rest
        Mesh insideCap;             // closes the inside part over all meshes (normals point out of the cone)
        Mesh outsideCap;            // the same triangles reversed, for the outside part
        StrokeCutStats stats;
        std::string error;
    };

    // Image-plane point of p; false when p is not in front of the eye.
    bool ProjectToStroke(const StrokeCutter& cutter, const float p[3], float out[2]);
    // Image-plane box of the vertices in front of the eye; false when there are none.
    bool StrokeProjectedBounds(const std::vector<const Mesh*>& meshes, const StrokeCutter& cutter, float outMin[2],
                               float outMax[2]);
    // An open stroke (x, y pairs, >= 2 points) made into a closed polygon: both ends are extended along their
    // last segment until well outside the box (boundsMin/Max, e.g. StrokeProjectedBounds), then joined by an
    // arc around it, so the polygon splits whatever lies in the box along the stroke. False for < 2 points.
    bool CloseOpenStroke(const std::vector<float>& open, const float boundsMin[2], const float boundsMax[2],
                         std::vector<float>& outClosed);
    // True when two non-adjacent edges of the closed polygon cross (the cut needs a simple polygon).
    bool StrokeSelfIntersects(const std::vector<float>& closed);

    // CPU cut of several meshes (the meshes of one object, same space) by the stroke's cone. Every triangle
    // the surface crosses is split along it: the crossings are found in the image plane (projection maps the
    // wedge planes to lines), with edge crossings computed from the edge's endpoints sorted by position, so
    // both triangles of an edge (and seam duplicates) get the same cut point; a corner ray passing through a
    // triangle adds a point there. The pieces are ear-clipped in the triangle's own plane and sorted inside /
    // outside by the image-plane point of their largest triangle's centroid. Caps: per wedge, the inside
    // part's boundary edges on it plus the corner rays' inside intervals (pierces paired along the ray)
    // are capped with BuildPlanarCap. Triangles behind the eye are split off at a near plane and stay outside.
    // Fails (error set) for fewer than 3 distinct points, a self-intersecting polygon, or degenerate vectors.
    bool CutMeshesByStroke(const std::vector<const Mesh*>& meshes, const StrokeCutter& cutter,
                           const StrokeCutSettings& settings, StrokeCutResult& out);
}

namespace SasamiEngine { using namespace Renderer; }
