#include "Application/Debug/RemoteControl/DebugMeshSliceCommands.h"
#include "Application/Tools/AppTools.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Editor/EditorWindows.h"
#include "Application/Editor/SceneHierarchyPanel.h"
#include "Application/Viewport/EngineViewport.h"
#include "Application/Object/StaticModel.h"
#include "Application/Object/StaticModelSlicer.h"
#include "Common/Math/MathUtil.h"
#include "Renderer/Geometry/MeshPlaneSlicer.h"
#include "Renderer/Geometry/MeshStrokeCutter.h"
#include "Renderer/Runtime/Renderer.h"

#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace SasamiEngine::Application::Debug
{
    namespace
    {
        using namespace Renderer::Geometry;
        using Source = MeshComponent::StaticMeshSource;

        // ---- selftest meshes --------------------------------------------------------------------

        void AddVertex(Mesh& mesh, float x, float y, float z, const float normal[3])
        {
            Vertex v{};
            v.position[0] = x;
            v.position[1] = y;
            v.position[2] = z;
            for (int k = 0; k < 3; ++k)
            {
                v.normal[k] = normal[k];
            }
            for (float& c : v.color)
            {
                c = 1.0f;
            }
            mesh.vertices.push_back(v);
        }

        // Quad a b c d (around its edge), wound so cross(b - a, c - a) points along `outward`.
        void AddQuad(Mesh& mesh, uint32_t a, uint32_t b, uint32_t c, uint32_t d, const float outward[3])
        {
            const float* pa = mesh.vertices[a].position;
            const float* pb = mesh.vertices[b].position;
            const float* pc = mesh.vertices[c].position;
            const float e1[3] = { pb[0] - pa[0], pb[1] - pa[1], pb[2] - pa[2] };
            const float e2[3] = { pc[0] - pa[0], pc[1] - pa[1], pc[2] - pa[2] };
            const float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
            if (n[0] * outward[0] + n[1] * outward[1] + n[2] * outward[2] >= 0.0f)
            {
                mesh.indices.insert(mesh.indices.end(), { a, b, c, a, c, d });
            }
            else
            {
                mesh.indices.insert(mesh.indices.end(), { a, c, b, a, d, c });
            }
        }

        // Unit cube [-0.5, 0.5]^3 with split normals (24 vertices): every edge is a position-only seam.
        Mesh MakeCube()
        {
            Mesh mesh = MakeEmptyMesh();
            for (int axis = 0; axis < 3; ++axis)
            {
                for (int sign : { -1, 1 })
                {
                    float n[3] = { 0, 0, 0 };
                    n[axis] = static_cast<float>(sign);
                    const int u = (axis + 1) % 3;
                    const int w = (axis + 2) % 3;
                    const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
                    const float corners[4][2] = { { -0.5f, -0.5f }, { 0.5f, -0.5f }, { 0.5f, 0.5f }, { -0.5f, 0.5f } };
                    for (const auto& corner : corners)
                    {
                        float p[3];
                        p[axis] = 0.5f * sign;
                        p[u] = corner[0];
                        p[w] = corner[1];
                        AddVertex(mesh, p[0], p[1], p[2], n);
                    }
                    AddQuad(mesh, base, base + 1, base + 2, base + 3, n);
                }
            }
            return mesh;
        }

        // Square ring around y: outer half size 1, inner 0.5, y in [-0.5, 0.5]; volume 3, shared vertices.
        Mesh MakeRing()
        {
            Mesh mesh = MakeEmptyMesh();
            const float zero[3] = { 0, 0, 0 };
            const float square[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
            // 0..3 outer bottom, 4..7 outer top, 8..11 inner bottom, 12..15 inner top
            for (float scale : { 1.0f, 0.5f })
            {
                for (float y : { -0.5f, 0.5f })
                {
                    for (const auto& c : square)
                    {
                        AddVertex(mesh, c[0] * scale, y, c[1] * scale, zero);
                    }
                }
            }
            const float up[3] = { 0, 1, 0 };
            const float down[3] = { 0, -1, 0 };
            for (uint32_t i = 0; i < 4; ++i)
            {
                const uint32_t j = (i + 1) % 4;
                const float mid[2] = { 0.5f * (square[i][0] + square[j][0]), 0.5f * (square[i][1] + square[j][1]) };
                const float out[3] = { mid[0], 0.0f, mid[1] };
                const float in[3] = { -mid[0], 0.0f, -mid[1] };
                AddQuad(mesh, i, j, 4 + j, 4 + i, out);            // outer wall
                AddQuad(mesh, 8 + i, 8 + j, 12 + j, 12 + i, in);   // inner wall faces the hole
                AddQuad(mesh, 4 + i, 4 + j, 12 + j, 12 + i, up);   // top
                AddQuad(mesh, i, j, 8 + j, 8 + i, down);           // bottom
            }
            return mesh;
        }

        Mesh Merged(const Mesh& a, const Mesh& b)
        {
            Mesh out = MakeEmptyMesh();
            AppendMesh(out, a);
            AppendMesh(out, b);
            return out;
        }

        double MeshArea(const Mesh& mesh)
        {
            double area = 0.0;
            for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
            {
                const float* a = mesh.vertices[mesh.indices[t]].position;
                const float* b = mesh.vertices[mesh.indices[t + 1]].position;
                const float* c = mesh.vertices[mesh.indices[t + 2]].position;
                const double e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
                const double e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
                const double n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
                area += 0.5 * std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            }
            return area;
        }

        bool Near(double a, double b, double tolerance)
        {
            return std::abs(a - b) <= tolerance * (std::max)(1.0, std::abs(b));
        }

        struct Checker
        {
            int checks = 0;
            std::string failure;

            void Expect(bool condition, const std::string& what)
            {
                ++checks;
                if (!condition && failure.empty())
                {
                    failure = what;
                }
            }
        };

        // Closed halves whose volumes add up to the source's (same sign).
        void ExpectClosedSplit(Checker& check, const char* name, const Mesh& source, const SlicePlane& plane,
                               double expectedPositive, MeshSliceResult& result)
        {
            MeshSliceSettings settings;
            check.Expect(SliceMesh(source, plane, settings, result), std::string(name) + ": SliceMesh failed");
            const Mesh positive = Merged(result.positive, result.positiveCap);
            const Mesh negative = Merged(result.negative, result.negativeCap);
            const double total = SignedMeshVolume(source);
            const double vp = SignedMeshVolume(positive);
            const double vn = SignedMeshVolume(negative);
            check.Expect(CountOpenEdges(positive) == 0, std::string(name) + ": positive side open");
            check.Expect(CountOpenEdges(negative) == 0, std::string(name) + ": negative side open");
            check.Expect(Near(vp + vn, total, 1e-5), std::string(name) + ": volumes do not add up");
            check.Expect(Near(std::abs(vp), expectedPositive, 1e-4), std::string(name) + ": positive volume "
                         + std::to_string(std::abs(vp)) + " != " + std::to_string(expectedPositive));
            check.Expect(vp * total >= 0.0 && vn * total >= 0.0, std::string(name) + ": a side's winding flipped");
            check.Expect(result.stats.openChains == 0 && result.stats.forcedEars == 0,
                         std::string(name) + ": open chains or forced ears");
        }

        SlicePlane Plane(float nx, float ny, float nz, float d)
        {
            SlicePlane plane;
            plane.normal[0] = nx;
            plane.normal[1] = ny;
            plane.normal[2] = nz;
            plane.distance = d;
            return plane;
        }

        // World-space signed volume of a model (local * component transform, as drawn).
        double WorldVolume(const StaticModel& model)
        {
            const MeshComponent& component = model.MeshComponentRef();
            double volume = 0.0;
            for (const Source& source : component.GetStaticMeshSources())
            {
                float full[16];
                Math::Mul4x4(source.localTransform, component.GetModelMatrix(), full);
                Mesh mesh = *source.mesh;
                for (Vertex& v : mesh.vertices)
                {
                    float p[3];
                    for (int k = 0; k < 3; ++k)
                    {
                        p[k] = v.position[0] * full[k] + v.position[1] * full[4 + k] + v.position[2] * full[8 + k] + full[12 + k];
                    }
                    std::memcpy(v.position, p, sizeof(p));
                }
                volume += SignedMeshVolume(mesh);
            }
            return volume;
        }

        // Open edges of all of a model's meshes together (slice pieces have identity local transforms).
        uint32_t ModelOpenEdges(const StaticModel& model)
        {
            Mesh all = MakeEmptyMesh();
            for (const Source& source : model.MeshComponentRef().GetStaticMeshSources())
            {
                AppendMesh(all, *source.mesh);
            }
            return CountOpenEdges(all);
        }

        StaticModel* MakeTestModel(ApplicationCore& app)
        {
            StaticModel* model = app.CreateStaticModel();
            if (model == nullptr)
            {
                return nullptr;
            }
            Source source;
            source.mesh = std::make_shared<const Mesh>(MakeCube());
            // Mirrored, offset local transform: baking must keep the drawn winding.
            Math::Identity4x4(source.localTransform);
            source.localTransform[0] = -1.0f;
            source.localTransform[12] = 0.2f;
            std::vector<Source> sources{ source };
            model->MeshComponentRef().AdoptGeneratedMeshes(std::move(sources));
            // Scale 2, yaw 30 deg, then a translation (row vectors).
            const float c = std::cos(0.5235988f) * 2.0f;
            const float s = std::sin(0.5235988f) * 2.0f;
            const float matrix[16] = { c, 0, -s, 0, 0, 2, 0, 0, s, 0, c, 0, 5, 1, -3, 1 };
            model->MeshComponentRef().SetModelMatrix(matrix);
            return model;
        }

        void ModelChecks(ApplicationCore& app, Checker& check)
        {
            std::vector<StaticModel*> created;
            // Plain slice.
            if (StaticModel* model = MakeTestModel(app))
            {
                created.push_back(model);
                const double before = WorldVolume(*model);
                float centre[3];
                check.Expect(StaticModelWorldCentre(*model, centre), "model: no centre");
                const float normal[3] = { 0.3f, 1.0f, 0.2f };
                StaticModelSliceOptions options;
                StaticModelSliceReport report;
                check.Expect(SliceStaticModel(app, *model, centre, normal, options, report), "model slice: " + report.error);
                check.Expect(report.pieces.size() == 2 && report.pieces[0] == model, "model slice: piece count");
                double after = 0.0;
                for (StaticModel* piece : report.pieces)
                {
                    if (piece != model)
                    {
                        created.push_back(piece);
                    }
                    after += WorldVolume(*piece);
                    check.Expect(ModelOpenEdges(*piece) == 0, "model slice: open piece");
                    check.Expect(piece->GetModelPath().empty(), "model slice: piece keeps a path");
                }
                check.Expect(Near(after, before, 1e-4), "model slice: world volume " + std::to_string(after) + " != "
                             + std::to_string(before));
                if (report.pieces.size() == 2)
                {
                    // Piece pivots sit on their own side of the plane.
                    const float* m0 = report.pieces[0]->MeshComponentRef().GetModelMatrix();
                    const float* m1 = report.pieces[1]->MeshComponentRef().GetModelMatrix();
                    const float s0 = (m0[12] - centre[0]) * normal[0] + (m0[13] - centre[1]) * normal[1] + (m0[14] - centre[2]) * normal[2];
                    const float s1 = (m1[12] - centre[0]) * normal[0] + (m1[13] - centre[1]) * normal[1] + (m1[14] - centre[2]) * normal[2];
                    check.Expect(s0 > 0.0f && s1 < 0.0f, "model slice: pivots on the wrong sides");
                }
                // A plane that misses the model changes nothing.
                const float far[3] = { 1000.0f, 1000.0f, 1000.0f };
                StaticModelSliceReport miss;
                check.Expect(!SliceStaticModel(app, *model, far, normal, options, miss), "model slice: missing plane cut");
            }
            // Fracture with solid caps.
            if (StaticModel* model = MakeTestModel(app))
            {
                created.push_back(model);
                const double before = WorldVolume(*model);
                StaticModelFractureOptions options;
                options.pieces = 6;
                options.seed = 7;
                options.slice.capMaterial = SliceCapMaterial::Solid;
                StaticModelSliceReport report;
                check.Expect(FractureStaticModel(app, *model, options, report), "fracture: " + report.error);
                check.Expect(report.pieces.size() == 6, "fracture: " + std::to_string(report.pieces.size()) + " pieces");
                double after = 0.0;
                bool solidCaps = true;
                for (StaticModel* piece : report.pieces)
                {
                    if (piece != model)
                    {
                        created.push_back(piece);
                    }
                    after += WorldVolume(*piece);
                    check.Expect(ModelOpenEdges(*piece) == 0, "fracture: open piece");
                    solidCaps &= piece->MeshComponentRef().GetStaticMeshSources().size() == 2;
                }
                check.Expect(solidCaps, "fracture: a piece lacks its solid cap mesh");
                check.Expect(Near(after, before, 1e-4), "fracture: world volume " + std::to_string(after) + " != "
                             + std::to_string(before));
            }
            // A cube split into two meshes (three faces each, like two materials): neither is closed alone,
            // the pieces are closed only because the caps are built over both meshes.
            if (StaticModel* model = app.CreateStaticModel())
            {
                created.push_back(model);
                const Mesh cube = MakeCube();
                std::vector<Source> sources(2);
                for (int half = 0; half < 2; ++half)
                {
                    Mesh mesh = MakeEmptyMesh();
                    mesh.vertices = cube.vertices;
                    mesh.indices.assign(cube.indices.begin() + half * 18, cube.indices.begin() + half * 18 + 18);
                    sources[half].mesh = std::make_shared<const Mesh>(std::move(mesh));
                }
                model->MeshComponentRef().AdoptGeneratedMeshes(std::move(sources));
                const float point[3] = { 0.1f, 0.05f, -0.02f };
                const float normal[3] = { 0.4f, 1.0f, -0.3f };
                StaticModelSliceReport report;
                check.Expect(SliceStaticModel(app, *model, point, normal, StaticModelSliceOptions{}, report),
                             "two meshes: " + report.error);
                for (StaticModel* piece : report.pieces)
                {
                    if (piece != model)
                    {
                        created.push_back(piece);
                    }
                    check.Expect(ModelOpenEdges(*piece) == 0, "two meshes: open piece");
                }
                check.Expect(report.stats.openChains == 0 && report.stats.capLoops == 2, "two meshes: caps");
            }
            if (app.IsRendererReady())
            {
                Internal::RendererAccess::Get(app).WaitForGPU();
            }
            for (StaticModel* model : created)
            {
                app.DeleteObject(model);
            }
            app.InvalidateRenderObjects();
        }

        std::string SelfTest(ApplicationCore& app)
        {
            Checker check;
            MeshSliceResult result;
            const Mesh cube = MakeCube();
            ExpectClosedSplit(check, "cube y=0.1", cube, Plane(0, 1, 0, 0.1f), 0.4, result);
            check.Expect(result.stats.capLoops == 2 && result.stats.capHoles == 0, "cube y=0.1: cap loops");
            check.Expect(Near(MeshArea(result.positiveCap), 1.0, 1e-5), "cube y=0.1: cap area");
            // Oblique plane through the centre: halves of equal volume by symmetry.
            ExpectClosedSplit(check, "cube oblique", cube, Plane(1, 2, 3, 0), 0.5, result);
            // Through two vertical edges and the +-z faces' own diagonals: no triangle is split, the cut
            // runs along existing edges only (vertices exactly on the plane).
            ExpectClosedSplit(check, "cube diagonal", cube, Plane(1, -1, 0, 0), 0.5, result);
            check.Expect(result.stats.cutTriangles == 0 && result.stats.capLoops == 2, "cube diagonal: cut "
                         + std::to_string(result.stats.cutTriangles) + " loops " + std::to_string(result.stats.capLoops));
            // Same cut moved off the diagonals (x - y > 0.1: a right triangle with legs 0.9): triangles are split.
            ExpectClosedSplit(check, "cube near diagonal", cube, Plane(1, -1, 0, 0.1f), 0.405, result);
            check.Expect(result.stats.cutTriangles > 0, "cube near diagonal: nothing cut");
            // Plane on the top face: everything lands below, nothing above.
            check.Expect(SliceMesh(cube, Plane(0, 1, 0, 0.5f), MeshSliceSettings{}, result), "cube top: failed");
            check.Expect(result.positive.indices.empty() && CountOpenEdges(result.negative) == 0
                         && Near(SignedMeshVolume(result.negative), SignedMeshVolume(cube), 1e-6), "cube top: split");

            // A ring cut across its axis: each cap is a square with a square hole.
            const Mesh ring = MakeRing();
            ExpectClosedSplit(check, "ring y=0", ring, Plane(0, 1, 0, 0), 1.5, result);
            check.Expect(result.stats.capHoles == 2 && result.stats.capLoops == 2, "ring y=0: holes "
                         + std::to_string(result.stats.capHoles));
            check.Expect(Near(MeshArea(result.positiveCap), 3.0, 1e-5), "ring y=0: cap area");
            // Along its axis: two separate cross-sections per side.
            ExpectClosedSplit(check, "ring x=0", ring, Plane(1, 0, 0, 0), 1.5, result);
            check.Expect(result.stats.capLoops == 4 && result.stats.capHoles == 0, "ring x=0: cap loops");

            // Non-indexed input gives the same volumes.
            Mesh flat = MakeEmptyMesh();
            for (uint32_t index : cube.indices)
            {
                flat.vertices.push_back(cube.vertices[index]);
            }
            ExpectClosedSplit(check, "cube non-indexed", flat, Plane(0, 0, 1, -0.3f), 0.8, result);

            // An open quad: cut, no cap, no crash.
            const Mesh quad;
            check.Expect(SliceMesh(quad, Plane(1, 0, 0, 0), MeshSliceSettings{}, result), "quad: failed");
            // openChains counts chain fragments (a walk may start mid-chain), so only "some".
            check.Expect(result.stats.openChains >= 2 && result.positiveCap.indices.empty()
                         && Near(MeshArea(result.positive) + MeshArea(result.negative), 4.0, 1e-6), "quad: open cut");

            // Deterministic.
            MeshSliceResult again;
            SliceMesh(ring, Plane(1, 2, 3, 0.1f), MeshSliceSettings{}, result);
            SliceMesh(ring, Plane(1, 2, 3, 0.1f), MeshSliceSettings{}, again);
            check.Expect(result.positiveCap.vertices.size() == again.positiveCap.vertices.size()
                         && result.positiveCap.indices == again.positiveCap.indices
                         && std::memcmp(result.positive.vertices.data(), again.positive.vertices.data(),
                                        result.positive.vertices.size() * sizeof(Vertex)) == 0, "not deterministic");

            ModelChecks(app, check);

            if (!check.failure.empty())
            {
                return "ERR selftest checks=" + std::to_string(check.checks) + " failed: " + check.failure;
            }
            return "OK selftest checks=" + std::to_string(check.checks);
        }

        // ---- stroke cut selftest --------------------------------------------------------------------

        // Eye at (0, 0, -5) looking +z at the unit cube: the cube spans depth 4.5..5.5, so a stroke inside
        // |x|, |y| < 0.09 crosses only the front and back faces and cuts out area * (5.5^3 - 4.5^3) / 3.
        constexpr double CUBE_DEPTH_FACTOR = (5.5 * 5.5 * 5.5 - 4.5 * 4.5 * 4.5) / 3.0;

        StrokeCutter CubeView(const std::vector<float>& points)
        {
            StrokeCutter cutter;
            cutter.eye[2] = -5.0f;
            cutter.points = points;
            return cutter;
        }

        // Both parts closed (surface + cap over all meshes), volumes adding up; expectedInside < 0 skips its check.
        void ExpectClosedStrokeCut(Checker& check, const std::string& name, const std::vector<const Mesh*>& meshes,
                                   const StrokeCutter& cutter, double expectedInside, StrokeCutResult& result)
        {
            const bool cut = CutMeshesByStroke(meshes, cutter, StrokeCutSettings{}, result);
            check.Expect(cut, name + ": failed: " + result.error);
            if (!cut)
            {
                return;
            }
            Mesh inside = MakeEmptyMesh();
            Mesh outside = MakeEmptyMesh();
            Mesh source = MakeEmptyMesh();
            for (size_t i = 0; i < meshes.size(); ++i)
            {
                AppendMesh(inside, result.inside[i]);
                AppendMesh(outside, result.outside[i]);
                AppendMesh(source, *meshes[i]);
            }
            AppendMesh(inside, result.insideCap);
            AppendMesh(outside, result.outsideCap);
            const double total = SignedMeshVolume(source);
            const double vi = SignedMeshVolume(inside);
            const double vo = SignedMeshVolume(outside);
            check.Expect(CountOpenEdges(inside) == 0, name + ": inside open (" + std::to_string(CountOpenEdges(inside)) + ")");
            check.Expect(CountOpenEdges(outside) == 0, name + ": outside open (" + std::to_string(CountOpenEdges(outside)) + ")");
            check.Expect(Near(vi + vo, total, 1e-5), name + ": volumes do not add up");
            check.Expect(vi * total > 0.0 && vo * total > 0.0, name + ": a part is empty or its winding flipped");
            if (expectedInside >= 0.0)
            {
                check.Expect(Near(std::abs(vi), expectedInside, 1e-4),
                             name + ": inside volume " + std::to_string(std::abs(vi)) + " != " + std::to_string(expectedInside));
            }
            const StrokeCutStats& s = result.stats;
            check.Expect(s.cut.openChains == 0 && s.failedTriangles == 0 && s.oddRays == 0 && s.cut.orphanHoles == 0,
                         name + ": openChains=" + std::to_string(s.cut.openChains) + " failed=" + std::to_string(s.failedTriangles)
                             + " oddRays=" + std::to_string(s.oddRays));
        }

        std::vector<float> Square(float x0, float y0, float x1, float y1)
        {
            return { x0, y0, x1, y0, x1, y1, x0, y1 };
        }

        // Eye (2, 0, 0) looking +z beside a box x, y in [-0.5, 0.5], z in [-3, 3]: half of it lies behind the eye.
        Mesh MakeLongBox()
        {
            Mesh box = MakeCube();
            for (Vertex& v : box.vertices)
            {
                v.position[2] *= 6.0f;
            }
            return box;
        }

        void StrokeModelChecks(ApplicationCore& app, Checker& check)
        {
            StaticModel* model = MakeTestModel(app);
            if (model == nullptr)
            {
                return;
            }
            std::vector<StaticModel*> created{ model };
            const double before = WorldVolume(*model);
            // A camera 10 m in front of the model's centre (5, 1, -3), looking +z; a square of 0.5 m half size there.
            StaticModelStrokeCut stroke;
            stroke.eye[0] = 5.0f;
            stroke.eye[1] = 1.0f;
            stroke.eye[2] = -13.0f;
            stroke.points = Square(-0.05f, -0.05f, 0.05f, 0.05f);
            StaticModelSliceOptions options;
            options.capMaterial = SliceCapMaterial::Solid;
            StaticModelSliceReport report;
            check.Expect(CutStaticModelByStroke(app, *model, stroke, options, report), "model stroke: " + report.error);
            check.Expect(report.pieces.size() == 2 && report.pieces[0] == model, "model stroke: piece count");
            double after = 0.0;
            for (StaticModel* piece : report.pieces)
            {
                if (piece != model)
                {
                    created.push_back(piece);
                }
                after += WorldVolume(*piece);
                check.Expect(ModelOpenEdges(*piece) == 0, "model stroke: open piece");
                check.Expect(piece->MeshComponentRef().GetStaticMeshSources().size() == 2, "model stroke: no solid cap mesh");
            }
            check.Expect(Near(after, before, 1e-4), "model stroke: world volume " + std::to_string(after) + " != "
                         + std::to_string(before));
            check.Expect(report.oddRays == 0 && report.failedTriangles == 0 && report.stats.openChains == 0, "model stroke: stats");
            // The cut-out prism (scale 2, 10 m away: 1 m square at the eye's 10 m) cut again, by an open stroke.
            if (report.pieces.size() == 2)
            {
                StaticModel* inner = report.pieces[1];
                const double innerBefore = WorldVolume(*inner);
                StaticModelStrokeCut split = stroke;
                split.points = { 0.0f, -0.2f, 0.0f, 0.2f };
                split.closed = false;
                StaticModelSliceReport again;
                check.Expect(CutStaticModelByStroke(app, *inner, split, options, again), "model open stroke: " + again.error);
                double innerAfter = 0.0;
                for (StaticModel* piece : again.pieces)
                {
                    if (piece != inner)
                    {
                        created.push_back(piece);
                    }
                    innerAfter += WorldVolume(*piece);
                    check.Expect(ModelOpenEdges(*piece) == 0, "model open stroke: open piece");
                }
                check.Expect(again.pieces.size() == 2 && Near(innerAfter, innerBefore, 1e-4), "model open stroke: volume");
            }
            // A stroke beside the model changes nothing.
            StaticModelStrokeCut miss = stroke;
            miss.points = Square(0.8f, 0.8f, 0.9f, 0.9f);
            StaticModelSliceReport missReport;
            check.Expect(!CutStaticModelByStroke(app, *model, miss, options, missReport), "model stroke: a missing stroke cut");

            if (app.IsRendererReady())
            {
                Internal::RendererAccess::Get(app).WaitForGPU();
            }
            for (StaticModel* piece : created)
            {
                app.DeleteObject(piece);
            }
            app.InvalidateRenderObjects();
        }

        std::string StrokeSelfTest(ApplicationCore& app)
        {
            Checker check;
            StrokeCutResult result;
            const Mesh cube = MakeCube();
            const std::vector<const Mesh*> cubeOnly{ &cube };

            ExpectClosedStrokeCut(check, "square", cubeOnly, CubeView(Square(-0.05f, -0.05f, 0.05f, 0.05f)),
                                  0.01 * CUBE_DEPTH_FACTOR, result);
            check.Expect(result.stats.pierces == 8, "square: pierces " + std::to_string(result.stats.pierces));
            // Clockwise order: same cut.
            ExpectClosedStrokeCut(check, "square cw", cubeOnly, CubeView({ -0.05f, -0.05f, -0.05f, 0.05f, 0.05f, 0.05f, 0.05f, -0.05f }),
                                  0.01 * CUBE_DEPTH_FACTOR, result);
            // Non-convex: an L of area 0.008.
            ExpectClosedStrokeCut(check, "L shape", cubeOnly,
                                  CubeView({ -0.06f, -0.06f, 0.06f, -0.06f, 0.06f, -0.02f, -0.02f, -0.02f, -0.02f, 0.06f, -0.06f, 0.06f }),
                                  0.008 * CUBE_DEPTH_FACTOR, result);
            // An octagon inside one triangle of each face: the cut is a loop with no crossing of a mesh edge.
            {
                std::vector<float> octagon;
                const float r = 0.004f;
                for (int i = 0; i < 8; ++i)
                {
                    const float angle = 0.78539816f * i;
                    octagon.push_back(0.03f + r * std::cos(angle));
                    octagon.push_back(-0.07f + r * std::sin(angle));
                }
                ExpectClosedStrokeCut(check, "loop", cubeOnly, CubeView(octagon), 2.0 * std::sqrt(2.0) * r * r * CUBE_DEPTH_FACTOR,
                                      result);
                check.Expect(result.stats.pierces == 16, "loop: pierces " + std::to_string(result.stats.pierces));
            }
            // Over the silhouette: corner rays that miss, cut through the side faces.
            ExpectClosedStrokeCut(check, "overhang", cubeOnly, CubeView(Square(0.03f, 0.03f, 0.3f, 0.3f)), -1.0, result);
            // Open vertical stroke through the centre: the plane x = 0, two halves.
            {
                StrokeCutter cutter = CubeView({});
                float lo[2];
                float hi[2];
                check.Expect(StrokeProjectedBounds(cubeOnly, cutter, lo, hi), "open: bounds");
                check.Expect(CloseOpenStroke({ 0.0f, -0.02f, 0.0f, 0.02f }, lo, hi, cutter.points), "open: close");
                check.Expect(!StrokeSelfIntersects(cutter.points), "open: closed polygon crosses itself");
                ExpectClosedStrokeCut(check, "open", cubeOnly, cutter, 0.5, result);
                // The two drawn points lie over the cube, so their rays pierce the front and back faces.
                check.Expect(result.stats.pierces == 4, "open: pierces " + std::to_string(result.stats.pierces));
                // A bent open stroke (two segments) through the cube.
                check.Expect(CloseOpenStroke({ -0.15f, -0.03f, 0.01f, 0.0f, 0.15f, 0.04f }, lo, hi, cutter.points), "bent: close");
                ExpectClosedStrokeCut(check, "bent", cubeOnly, cutter, -1.0, result);
            }
            // The face x = 0.5 seen edge-on (its plane holds the eye): inside = the half square x < 0.
            {
                StrokeCutter cutter = CubeView(Square(-0.05f, -0.05f, 0.05f, 0.05f));
                cutter.eye[0] = 0.5f;
                ExpectClosedStrokeCut(check, "edge-on face", cubeOnly, cutter, 0.005 * CUBE_DEPTH_FACTOR, result);
            }
            // Two meshes, neither closed alone.
            {
                Mesh halves[2] = { MakeEmptyMesh(), MakeEmptyMesh() };
                for (int half = 0; half < 2; ++half)
                {
                    halves[half].vertices = cube.vertices;
                    halves[half].indices.assign(cube.indices.begin() + half * 18, cube.indices.begin() + half * 18 + 18);
                }
                ExpectClosedStrokeCut(check, "two meshes", { &halves[0], &halves[1] },
                                      CubeView({ -0.07f, -0.04f, 0.05f, -0.06f, 0.02f, 0.07f }), -1.0, result);
            }
            // Half the box behind the eye: split off at the near plane, all outside.
            {
                const Mesh box = MakeLongBox();
                StrokeCutter cutter;
                cutter.eye[0] = 2.0f;
                cutter.points = Square(-1.2f, -0.1f, -0.8f, 0.1f);
                ExpectClosedStrokeCut(check, "behind", { &box }, cutter, -1.0, result);
                check.Expect(result.stats.behindTriangles > 0, "behind: nothing behind");
            }
            // Refused: self-intersecting, too few points.
            check.Expect(!CutMeshesByStroke(cubeOnly, CubeView({ -0.05f, -0.05f, 0.05f, 0.05f, 0.05f, -0.05f, -0.05f, 0.05f }),
                                            StrokeCutSettings{}, result), "bow tie accepted");
            check.Expect(!CutMeshesByStroke(cubeOnly, CubeView({ 0.0f, 0.0f, 0.01f, 0.0f }), StrokeCutSettings{}, result),
                         "two points accepted");
            // Deterministic.
            {
                StrokeCutResult again;
                const StrokeCutter cutter = CubeView({ -0.07f, -0.04f, 0.05f, -0.06f, 0.02f, 0.07f });
                CutMeshesByStroke(cubeOnly, cutter, StrokeCutSettings{}, result);
                CutMeshesByStroke(cubeOnly, cutter, StrokeCutSettings{}, again);
                check.Expect(result.insideCap.indices == again.insideCap.indices && result.inside[0].indices == again.inside[0].indices
                             && result.inside[0].vertices.size() == again.inside[0].vertices.size()
                             && std::memcmp(result.inside[0].vertices.data(), again.inside[0].vertices.data(),
                                            result.inside[0].vertices.size() * sizeof(Vertex)) == 0, "stroke: not deterministic");
            }

            StrokeModelChecks(app, check);

            if (!check.failure.empty())
            {
                return "ERR selftest checks=" + std::to_string(check.checks) + " failed: " + check.failure;
            }
            return "OK selftest checks=" + std::to_string(check.checks);
        }

        // ---- commands ---------------------------------------------------------------------------

        bool ParseCapOptions(const std::map<std::string, std::string>& values, StaticModelSliceOptions& options,
                             std::string& error)
        {
            if (auto it = values.find("caps"); it != values.end())
            {
                const std::optional<bool> on = ParseOnOff(it->second);
                if (!on)
                {
                    error = "caps=0|1";
                    return false;
                }
                options.caps = *on;
            }
            if (auto it = values.find("cap"); it != values.end())
            {
                if (it->second != "same" && it->second != "solid")
                {
                    error = "cap=same|solid";
                    return false;
                }
                options.capMaterial = it->second == "solid" ? SliceCapMaterial::Solid : SliceCapMaterial::Same;
            }
            if (auto it = values.find("capcolor"); it != values.end() && !ParseFloat3(it->second, options.capColor))
            {
                error = "capcolor=r,g,b";
                return false;
            }
            if (auto it = values.find("uv"); it != values.end())
            {
                const std::optional<float> scale = ParseFloat(it->second);
                if (!scale)
                {
                    error = "uv=<scale>";
                    return false;
                }
                options.capUvScale = *scale;
            }
            return true;
        }

        // The selected static model, validated first: the editor only validates it in Draw, which a hidden UI skips.
        StaticModel* SelectedStaticModel(ApplicationCore& app)
        {
            EditorSelection& selection = Tools::GetEditorWindows(app).Selection();
            SceneHierarchyPanel::ValidateSelection(app, selection);
            return selection.kind == EditorObjectKind::StaticModel ? static_cast<StaticModel*>(selection.object) : nullptr;
        }

        // model=<index into GetStaticModels()>, else the editor selection (null).
        bool ParseTarget(const ApplicationCore& app, const std::map<std::string, std::string>& values, StaticModel*& out,
                         std::string& error)
        {
            out = nullptr;
            auto it = values.find("model");
            if (it == values.end())
            {
                return true;
            }
            const std::optional<int> index = ParseInt(it->second);
            const std::vector<StaticModel*> models = app.GetStaticModels();
            if (!index || *index < 0 || static_cast<size_t>(*index) >= models.size())
            {
                error = "model=<0.." + std::to_string(models.empty() ? 0 : models.size() - 1) + ">";
                return false;
            }
            out = models[static_cast<size_t>(*index)];
            return true;
        }

        std::string FormatReport(const ApplicationCore& app, const std::string& head, const StaticModelSliceReport& report)
        {
            std::ostringstream out;
            out << head << " cuts=" << report.cuts << " tris=" << report.triangles
                << " cutTris=" << report.stats.cutTriangles << " capLoops=" << report.stats.capLoops
                << " capHoles=" << report.stats.capHoles << " capTris=" << report.stats.capTriangles
                << " openChains=" << report.stats.openChains << " orphanHoles=" << report.stats.orphanHoles
                << " forcedEars=" << report.stats.forcedEars << " ms=" << FormatFloat(static_cast<float>(report.milliseconds))
                << " staticModels=" << app.GetStaticModels().size();
            return out.str();
        }

        // Whether a model can be capped: open edges by exact position over all its meshes (local transforms applied).
        std::string Info(ApplicationCore& app, const std::vector<std::string>& args)
        {
            std::map<std::string, std::string> values;
            StaticModel* model = nullptr;
            std::string error;
            if (!ParseKeyValues(args, { "model" }, values) || !ParseTarget(app, values, model, error))
            {
                return "ERR usage: mesh.slice info [model=N] " + error;
            }
            if (model == nullptr)
            {
                model = SelectedStaticModel(app);
            }
            if (model == nullptr)
            {
                return "ERR select a static model or pass model=N";
            }
            Mesh all = MakeEmptyMesh();
            size_t meshes = 0;
            for (const Source& source : model->MeshComponentRef().GetStaticMeshSources())
            {
                if (!source.mesh)
                {
                    continue;
                }
                Mesh mesh = *source.mesh;
                for (Vertex& v : mesh.vertices)
                {
                    float p[3];
                    const float* l = source.localTransform;
                    for (int k = 0; k < 3; ++k)
                    {
                        p[k] = v.position[0] * l[k] + v.position[1] * l[4 + k] + v.position[2] * l[8 + k] + l[12 + k];
                    }
                    std::memcpy(v.position, p, sizeof(p));
                }
                AppendMesh(all, mesh);
                ++meshes;
            }
            std::string reason;
            const bool sliceable = CanSliceStaticModel(*model, &reason);
            return "OK meshes=" + std::to_string(meshes) + " tris=" + std::to_string(all.indices.size() / 3)
                 + " verts=" + std::to_string(all.vertices.size()) + " openEdges=" + std::to_string(CountOpenEdges(all))
                 + " volume=" + FormatFloat(static_cast<float>(SignedMeshVolume(all))) + " path=" + model->GetModelPath()
                 + " sliceable=" + (sliceable ? "1" : "0 (" + reason + ")");
        }

        std::string Slice(ApplicationCore& app, const std::vector<std::string>& args)
        {
            std::map<std::string, std::string> values;
            if (!ParseKeyValues(args, { "model", "at", "normal", "gap", "caps", "cap", "capcolor", "uv" }, values))
            {
                return "ERR usage: mesh.slice [model=N] [at=x,y,z] [normal=x,y,z] [gap=G] [caps=0|1] [cap=same|solid] "
                       "[capcolor=r,g,b] [uv=S] | selftest";
            }
            StaticModel* model = nullptr;
            std::string error;
            StaticModelSliceOptions options;
            if (!ParseTarget(app, values, model, error) || !ParseCapOptions(values, options, error))
            {
                return "ERR " + error;
            }
            float normal[3] = { 0.0f, 1.0f, 0.0f };
            if (auto it = values.find("normal"); it != values.end() && !ParseFloat3(it->second, normal))
            {
                return "ERR normal=x,y,z";
            }
            if (auto it = values.find("gap"); it != values.end())
            {
                const std::optional<float> gap = ParseFloat(it->second);
                if (!gap)
                {
                    return "ERR gap=<metres>";
                }
                options.gap = *gap;
            }
            float point[3] = { 0.0f, 0.0f, 0.0f };
            if (auto it = values.find("at"); it != values.end())
            {
                if (!ParseFloat3(it->second, point))
                {
                    return "ERR at=x,y,z";
                }
            }
            else
            {
                const StaticModel* target = model != nullptr ? model : SelectedStaticModel(app);
                if (target == nullptr || !StaticModelWorldCentre(*target, point))
                {
                    return "ERR no model (select one or pass model=N) or it is empty";
                }
            }
            StaticModelSliceReport report;
            const std::string result = Tools::GetEditorWindows(app).SliceModel(app, model, point, normal, options, report);
            if (result.rfind("OK", 0) != 0)
            {
                return result;
            }
            return FormatReport(app, result, report);
        }

        std::string Fracture(ApplicationCore& app, const std::vector<std::string>& args)
        {
            std::map<std::string, std::string> values;
            if (!ParseKeyValues(args, { "model", "pieces", "seed", "jitter", "explode", "caps", "cap", "capcolor", "uv" }, values))
            {
                return "ERR usage: mesh.fracture [model=N] [pieces=8] [seed=1] [jitter=0.25] [explode=0] [caps=0|1] "
                       "[cap=same|solid] [capcolor=r,g,b] [uv=S]";
            }
            StaticModel* model = nullptr;
            std::string error;
            StaticModelFractureOptions options;
            if (!ParseTarget(app, values, model, error) || !ParseCapOptions(values, options.slice, error))
            {
                return "ERR " + error;
            }
            if (auto it = values.find("pieces"); it != values.end())
            {
                const std::optional<uint32_t> pieces = ParseUintInRange(it->second, 2, 256);
                if (!pieces)
                {
                    return "ERR pieces=2..256";
                }
                options.pieces = *pieces;
            }
            if (auto it = values.find("seed"); it != values.end())
            {
                const std::optional<uint32_t> seed = ParseUintInRange(it->second, 0, 0xFFFFFFFFu);
                if (!seed)
                {
                    return "ERR seed=<uint>";
                }
                options.seed = *seed;
            }
            for (const auto& [key, target] : { std::pair<const char*, float*>{ "jitter", &options.jitter },
                                               std::pair<const char*, float*>{ "explode", &options.explode } })
            {
                if (auto it = values.find(key); it != values.end())
                {
                    const std::optional<float> value = ParseFloat(it->second);
                    if (!value)
                    {
                        return std::string("ERR ") + key + "=<float>";
                    }
                    *target = *value;
                }
            }
            StaticModelSliceReport report;
            const std::string result = Tools::GetEditorWindows(app).FractureModel(app, model, options, report);
            if (result.rfind("OK", 0) != 0)
            {
                return result;
            }
            return FormatReport(app, result, report);
        }

        // closed=auto|0|1 -> EditorStrokeCutTool::Closing.
        bool ParseClosing(const std::map<std::string, std::string>& values, EditorStrokeCutTool::Closing& out)
        {
            out = EditorStrokeCutTool::Closing::Auto;
            auto it = values.find("closed");
            if (it == values.end() || it->second == "auto")
            {
                return true;
            }
            if (it->second != "0" && it->second != "1")
            {
                return false;
            }
            out = it->second == "1" ? EditorStrokeCutTool::Closing::Closed : EditorStrokeCutTool::Closing::Open;
            return true;
        }

        // mesh.cut x,y x,y ... (view pixels of the active view) | draw: arms the editor's stroke tool.
        std::string StrokeCut(ApplicationCore& app, const std::vector<std::string>& args)
        {
            const char* usage = "ERR usage: mesh.cut <x,y> <x,y> <x,y>... [closed=auto|0|1] [model=N] [gap=G] [caps=0|1] "
                                "[cap=same|solid] [capcolor=r,g,b] [uv=S] | draw [closed=...] [same options] | selftest";
            const bool draw = !args.empty() && args[0] == "draw";
            std::vector<std::string> keyValues;
            std::vector<float> pixels;
            for (size_t i = draw ? 1 : 0; i < args.size(); ++i)
            {
                const std::string& arg = args[i];
                if (arg.find('=') != std::string::npos)
                {
                    keyValues.push_back(arg);
                    continue;
                }
                const size_t comma = arg.find(',');
                const std::optional<float> x = comma == std::string::npos ? std::nullopt : ParseFloat(arg.substr(0, comma));
                const std::optional<float> y = comma == std::string::npos ? std::nullopt : ParseFloat(arg.substr(comma + 1));
                if (!x || !y)
                {
                    return usage;
                }
                pixels.push_back(*x);
                pixels.push_back(*y);
            }
            std::map<std::string, std::string> values;
            if (!ParseKeyValues(keyValues, { "closed", "model", "gap", "caps", "cap", "capcolor", "uv" }, values))
            {
                return usage;
            }
            StaticModel* model = nullptr;
            std::string error;
            StaticModelSliceOptions options;
            EditorStrokeCutTool::Closing closing = EditorStrokeCutTool::Closing::Auto;
            if (!ParseTarget(app, values, model, error) || !ParseCapOptions(values, options, error))
            {
                return "ERR " + error;
            }
            if (!ParseClosing(values, closing))
            {
                return "ERR closed=auto|0|1";
            }
            if (auto it = values.find("gap"); it != values.end())
            {
                const std::optional<float> gap = ParseFloat(it->second);
                if (!gap)
                {
                    return "ERR gap=<metres>";
                }
                options.gap = *gap;
            }
            EditorWindows& editor = Tools::GetEditorWindows(app);
            if (draw)
            {
                if (SelectedStaticModel(app) == nullptr)
                {
                    return "ERR select a static model first";
                }
                editor.StrokeCutTool().Arm(options, closing);
                return "OK armed: drag a stroke in the view";
            }
            if (pixels.size() < 4)
            {
                return usage;
            }
            const EngineViewport view = app.GetActiveView();
            if (!view.IsValid())
            {
                return "ERR no active view";
            }
            StaticModelStrokeCut stroke;
            BuildStrokeCutFromViewPixels(view.BuildProxy(), view.width, view.height, pixels,
                                         EditorStrokeCutTool::IsClosedStroke(pixels, closing), stroke);
            StaticModelSliceReport report;
            const std::string result = editor.CutModelByStroke(app, model, stroke, options, report);
            if (result.rfind("OK", 0) != 0)
            {
                return result;
            }
            return FormatReport(app, result, report) + " closed=" + (stroke.closed ? "1" : "0")
                 + " failed=" + std::to_string(report.failedTriangles) + " oddRays=" + std::to_string(report.oddRays);
        }
    }

    void RegisterMeshSliceCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("mesh.slice",
            "[model=N] [at=x,y,z] [normal=x,y,z] [gap=G] [caps=0|1] [cap=same|solid] [capcolor=r,g,b] [uv=S] | info [model=N] "
            "| selftest - cut a static model (default: the editor selection, plane through its box centre, normal 0,1,0) "
            "into two separate StaticModels; the cut is capped where the surface is closed (info: openEdges=0)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() == 1 && args[0] == "selftest")
                {
                    return SelfTest(app);
                }
                if (!args.empty() && args[0] == "info")
                {
                    return Info(app, std::vector<std::string>(args.begin() + 1, args.end()));
                }
                return Slice(app, args);
            });
        registry.Register("mesh.fracture",
            "[model=N] [pieces=8] [seed=1] [jitter=0.25] [explode=0] [caps=0|1] [cap=same|solid] [capcolor=r,g,b] [uv=S] - "
            "break a static model into separate StaticModels by repeated random plane cuts",
            [&app](const std::vector<std::string>& args) -> std::string { return Fracture(app, args); });
        registry.Register("mesh.cut",
            "<x,y> <x,y> <x,y>... [closed=auto|0|1] [model=N] [gap=G] [caps=0|1] [cap=same|solid] [capcolor=r,g,b] [uv=S] "
            "| draw [closed=...] | selftest - cut a static model (default: the editor selection) along a stroke in view "
            "pixels, extruded away from the view camera: closed (end within 20 px of the start, or closed=1) cuts out what is "
            "inside it, open splits the model along it; draw arms the editor tool (left drag in the view)",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() == 1 && args[0] == "selftest")
                {
                    return StrokeSelfTest(app);
                }
                return StrokeCut(app, args);
            });
    }
}
