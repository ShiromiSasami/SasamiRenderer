#pragma once

#include "Renderer/Geometry/MeshPlaneSlicer.h"
#include "Renderer/Scene/RenderCameraProxy.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;

    enum class SliceCapMaterial
    {
        Same,   // the whole cap of a side joins its first mesh, with that mesh's material and textures (planar uv)
        Solid,  // all caps of a piece form one extra mesh: the first mesh's material, capColor, no textures
    };

    struct StaticModelSliceOptions
    {
        bool caps = true;
        SliceCapMaterial capMaterial = SliceCapMaterial::Same;
        float capColor[3] = { 0.75f, 0.32f, 0.22f };  // linear base colour for Solid caps
        float capUvScale = 1.0f;
        // SliceStaticModel: world distance the two pieces end up apart, each moved half of it along the normal.
        float gap = 0.0f;
    };

    struct StaticModelFractureOptions
    {
        uint32_t pieces = 8;
        uint32_t seed = 1;
        // Cut point = centre of the piece's box + jitter * extent * U(-0.5, 0.5) per axis.
        float jitter = 0.25f;
        // World distance each piece is pushed away from the model's centre.
        float explode = 0.0f;
        StaticModelSliceOptions slice;
    };

    struct StaticModelSliceReport
    {
        // pieces[0] is the source model (its meshes were replaced); the others are new StaticModels.
        std::vector<StaticModel*> pieces;
        Renderer::Geometry::MeshSliceStats stats;
        uint32_t triangles = 0;   // sum over the pieces, caps included
        uint32_t cuts = 0;        // plane cuts that split something
        uint32_t failedTriangles = 0;  // stroke cuts: triangles kept whole because their crossings did not chain
        uint32_t oddRays = 0;          // stroke cuts: corner rays with an odd hit count (caps left open there)
        double milliseconds = 0.0;
        std::string error;
    };

    // A stroke drawn on a view, in world space (see Renderer::Geometry::StrokeCutter): the cut surface is
    // eye + (right * x + up * y + forward) * s, s > 0, for (x, y) along the stroke. For a camera:
    // right = cameraRight / proj[0], up = cameraUp / proj[5], forward = cameraForward - proj[8] * right
    // - proj[9] * up (cameraForward for a centred frustum), and
    // x, y = the stroke in normalized device coordinates (BuildStrokeCutFromViewPixels does this).
    struct StaticModelStrokeCut
    {
        float eye[3] = { 0.0f, 0.0f, 0.0f };
        float right[3] = { 1.0f, 0.0f, 0.0f };
        float up[3] = { 0.0f, 1.0f, 0.0f };
        float forward[3] = { 0.0f, 0.0f, 1.0f };
        std::vector<float> points;  // x0, y0, x1, y1, ...
        // Closed: the polygon cuts out what lies inside it (a cookie cutter). Open: both ends are extended
        // past the model and joined around it, so the model is split in two along the stroke.
        bool closed = true;
    };

    // Static models that can be cut: loaded / built (not loading), not instanced ([instance] placements),
    // no dynamicVertices meshes (their CPU copy is not what is drawn), and at least one triangle.
    bool CanSliceStaticModel(const StaticModel& model, std::string* reason);
    // World position of the centre of the model's local box (the default slice point). False when empty.
    bool StaticModelWorldCentre(const StaticModel& model, float outCentre[3]);

    // Cuts `model` (CPU, main thread) by the world plane through worldPoint with worldNormal and splits the
    // result into separate StaticModels: the source model keeps one side, a new model gets the other. Each
    // piece's vertices are re-centred on its box centre (local mesh transforms baked in), so its pivot sits
    // on the piece. Fails without changing anything when the plane misses the model (one side empty).
    // Waits for the GPU before replacing meshes in use. The pieces have no asset path, so scene save skips
    // them and the editor cannot duplicate / undo them.
    bool SliceStaticModel(ApplicationCore& app, StaticModel& model, const float worldPoint[3], const float worldNormal[3],
                          const StaticModelSliceOptions& options, StaticModelSliceReport& report);

    // Breaks `model` into up to options.pieces StaticModels by repeated random plane cuts: each step cuts the
    // piece with the largest box (std::mt19937 from seed, normals uniform on the sphere). Not a Voronoi
    // fracture: pieces are convex only when the model is.
    bool FractureStaticModel(ApplicationCore& app, StaticModel& model, const StaticModelFractureOptions& options,
                             StaticModelSliceReport& report);

    // Cuts `model` along a stroke extruded away from the eye (Renderer::Geometry::CutMeshesByStroke in
    // component space) into two StaticModels: the source model keeps the part outside the stroke, a new model
    // gets the part inside (for an open stroke: the side the closing arc encloses). options.gap moves the inside
    // piece toward the eye by that world distance. Fails without changes when the stroke misses the model or
    // covers all of it. Same limits as SliceStaticModel (no asset path, scene save skips the pieces).
    bool CutStaticModelByStroke(ApplicationCore& app, StaticModel& model, const StaticModelStrokeCut& stroke,
                                const StaticModelSliceOptions& options, StaticModelSliceReport& report);

    // Stroke in view pixels (top-left origin, x0, y0, x1, y1, ...) of a view of width x height drawn with
    // `camera` -> world-space StaticModelStrokeCut. False for a zero-sized view.
    bool BuildStrokeCutFromViewPixels(const Renderer::RenderCameraProxy& camera, float width, float height,
                                      const std::vector<float>& pixels, bool closed, StaticModelStrokeCut& out);
}

namespace SasamiEngine { using namespace Application; }
