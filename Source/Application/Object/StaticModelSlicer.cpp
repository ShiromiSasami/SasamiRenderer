#include "Application/Object/StaticModelSlicer.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Object/StaticModel.h"
#include "Common/Math/MathUtil.h"
#include "Renderer/Geometry/MeshStrokeCutter.h"
#include "Renderer/Runtime/Renderer.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <memory>
#include <random>

namespace SasamiEngine::Application
{
    namespace
    {
        using Source = MeshComponent::StaticMeshSource;
        using Renderer::Geometry::AppendMesh;
        using Renderer::Geometry::MakeEmptyMesh;
        using Renderer::Geometry::MeshSliceResult;
        using Renderer::Geometry::MeshSliceSettings;
        using Renderer::Geometry::MeshSliceStats;
        using Renderer::Geometry::SlicePlane;

        // Solid caps ride in their source's mesh while pieces are cut again (so every mesh stays closed)
        // and are split out when the pieces are built. Cap vertices are never shared with the surface,
        // and cut points between two tagged vertices stay tagged.
        constexpr float CAP_TAG_ALPHA = -2.0f;

        // Meshes in component space (local transforms baked in).
        struct Piece
        {
            std::vector<Source> sources;
        };

        struct Bounds
        {
            float min[3] = { 0, 0, 0 };
            float max[3] = { 0, 0, 0 };
            bool any = false;

            void Add(const float p[3])
            {
                for (int k = 0; k < 3; ++k)
                {
                    min[k] = any ? (std::min)(min[k], p[k]) : p[k];
                    max[k] = any ? (std::max)(max[k], p[k]) : p[k];
                }
                any = true;
            }
            float Volume() const
            {
                // Flat pieces still get a size, so they can be picked when nothing else is left.
                const float e[3] = { max[0] - min[0], max[1] - min[1], max[2] - min[2] };
                const float floorSize = (std::max)({ e[0], e[1], e[2] }) * 1e-3f;
                return (std::max)(e[0], floorSize) * (std::max)(e[1], floorSize) * (std::max)(e[2], floorSize);
            }
        };

        Bounds PieceBounds(const Piece& piece)
        {
            Bounds bounds;
            for (const Source& source : piece.sources)
            {
                for (const Vertex& vertex : source.mesh->vertices)
                {
                    bounds.Add(vertex.position);
                }
            }
            return bounds;
        }

        uint32_t TriangleCount(const Mesh& mesh)
        {
            return static_cast<uint32_t>((mesh.indices.empty() ? mesh.vertices.size() : mesh.indices.size()) / 3);
        }

        bool IsIdentity(const float m[16])
        {
            for (int i = 0; i < 16; ++i)
            {
                if (m[i] != ((i % 5 == 0) ? 1.0f : 0.0f))
                {
                    return false;
                }
            }
            return true;
        }

        void Normalize3(float v[3])
        {
            const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (length > 0.0f)
            {
                for (int k = 0; k < 3; ++k)
                {
                    v[k] /= length;
                }
            }
        }

        // Local mesh transform baked into the vertices: positions * L, normals * (L^-1)^T. The vertices
        // land where L put them before, so the drawn winding is unchanged even when L mirrors.
        Source BakeSource(const Source& source)
        {
            Source baked = source;
            Math::Identity4x4(baked.localTransform);
            if (IsIdentity(source.localTransform))
            {
                return baked;
            }
            Mesh mesh = *source.mesh;
            const float* l = source.localTransform;
            float inverse[16];
            const bool invertible = Math::Invert4x4(l, inverse);
            for (Vertex& vertex : mesh.vertices)
            {
                float p[3];
                Math::TransformPoint(l, vertex.position, p);
                std::copy(p, p + 3, vertex.position);
                if (invertible)
                {
                    // n' = n * (L^-1)^T: n'[k] = sum_j n[j] * inverse[k][j].
                    float n[3];
                    for (int k = 0; k < 3; ++k)
                    {
                        n[k] = vertex.normal[0] * inverse[k * 4 + 0] + vertex.normal[1] * inverse[k * 4 + 1]
                             + vertex.normal[2] * inverse[k * 4 + 2];
                    }
                    Normalize3(n);
                    std::copy(n, n + 3, vertex.normal);
                }
            }
            baked.mesh = std::make_shared<const Mesh>(std::move(mesh));
            return baked;
        }

        Piece BakeModel(const StaticModel& model)
        {
            Piece piece;
            for (const Source& source : model.MeshComponentRef().GetStaticMeshSources())
            {
                if (source.mesh && TriangleCount(*source.mesh) > 0)
                {
                    piece.sources.push_back(BakeSource(source));
                }
            }
            return piece;
        }

        // World plane -> component space of `model` (x_w = x_c * M).
        bool ComponentPlane(const float model[16], const float worldPoint[3], const float worldNormal[3], SlicePlane& out)
        {
            float inverse[16];
            if (!Math::Invert4x4(model, inverse))
            {
                return false;
            }
            float point[3];
            Math::TransformPoint(inverse, worldPoint, point);
            // n_w . (x_c M) = (M n_w) . x_c, column-wise: n_c[j] = sum_k M[j][k] n_w[k].
            for (int j = 0; j < 3; ++j)
            {
                out.normal[j] = model[j * 4 + 0] * worldNormal[0] + model[j * 4 + 1] * worldNormal[1]
                              + model[j * 4 + 2] * worldNormal[2];
            }
            Normalize3(out.normal);
            out.distance = out.normal[0] * point[0] + out.normal[1] * point[1] + out.normal[2] * point[2];
            return out.normal[0] != 0.0f || out.normal[1] != 0.0f || out.normal[2] != 0.0f;
        }

        void AddStats(MeshSliceStats& total, const MeshSliceStats& add)
        {
            total.cutTriangles += add.cutTriangles;
            total.capLoops += add.capLoops;
            total.capHoles += add.capHoles;
            total.capTriangles += add.capTriangles;
            total.openChains += add.openChains;
            total.orphanHoles += add.orphanHoles;
            total.forcedEars += add.forcedEars;
        }

        // False when one side is empty (the plane misses the piece). Every mesh is cut alone, then each side is
        // capped once over all its meshes (a closed object split by material is closed only as a whole, and
        // so is a piece whose earlier Solid cap became its own mesh); the cap joins the side's first mesh.
        bool CutPiece(const Piece& in, const SlicePlane& plane, const StaticModelSliceOptions& options,
                      Piece& outPositive, Piece& outNegative, MeshSliceStats& stats)
        {
            const Bounds bounds = PieceBounds(in);
            const float extent[3] = { bounds.max[0] - bounds.min[0], bounds.max[1] - bounds.min[1], bounds.max[2] - bounds.min[2] };
            MeshSliceSettings settings;
            settings.caps = false;
            settings.capUvScale = options.capUvScale;
            // One tolerance for every mesh, so a vertex shared by two meshes snaps the same way in both.
            settings.planeEpsilon = (std::max)(std::sqrt(extent[0] * extent[0] + extent[1] * extent[1] + extent[2] * extent[2]),
                                               1e-30f) * 1e-6f;

            struct SidePart
            {
                const Source* source;
                Mesh mesh;
                std::vector<uint8_t> onPlane;
            };
            std::vector<SidePart> positive;
            std::vector<SidePart> negative;
            MeshSliceStats local;
            for (const Source& source : in.sources)
            {
                MeshSliceResult result;
                if (!Renderer::Geometry::SliceMesh(*source.mesh, plane, settings, result))
                {
                    continue;
                }
                AddStats(local, result.stats);
                if (!result.positive.indices.empty())
                {
                    positive.push_back(SidePart{ &source, std::move(result.positive), std::move(result.positiveOnPlane) });
                }
                if (!result.negative.indices.empty())
                {
                    negative.push_back(SidePart{ &source, std::move(result.negative), std::move(result.negativeOnPlane) });
                }
            }
            if (positive.empty() || negative.empty())
            {
                return false;
            }

            const auto finish = [&](std::vector<SidePart>& parts, bool positiveSide, Piece& out) {
                if (options.caps)
                {
                    std::vector<Renderer::Geometry::SliceCapPart> capParts;
                    for (const SidePart& part : parts)
                    {
                        capParts.push_back({ &part.mesh, &part.onPlane });
                    }
                    MeshSliceSettings capSettings = settings;
                    capSettings.caps = true;
                    Mesh cap = MakeEmptyMesh();
                    Renderer::Geometry::BuildSliceCap(capParts, plane, positiveSide, capSettings, cap, local);
                    if (options.capMaterial == SliceCapMaterial::Solid)
                    {
                        for (Vertex& vertex : cap.vertices)
                        {
                            vertex.color[3] = CAP_TAG_ALPHA;
                        }
                    }
                    AppendMesh(parts.front().mesh, cap);
                }
                for (SidePart& part : parts)
                {
                    Source source = *part.source;
                    source.mesh = std::make_shared<const Mesh>(std::move(part.mesh));
                    out.sources.push_back(std::move(source));
                }
            };
            Piece positivePiece;
            Piece negativePiece;
            finish(positive, true, positivePiece);
            finish(negative, false, negativePiece);
            AddStats(stats, local);
            outPositive = std::move(positivePiece);
            outNegative = std::move(negativePiece);
            return true;
        }

        // Final sources of one piece: Solid caps split out into one mesh, vertices re-centred on the box
        // centre (returned in outCentre, component space).
        std::vector<Source> FinishPiece(const Piece& piece, const StaticModelSliceOptions& options, float outCentre[3],
                                        uint32_t& triangles)
        {
            const Bounds bounds = PieceBounds(piece);
            for (int k = 0; k < 3; ++k)
            {
                outCentre[k] = 0.5f * (bounds.min[k] + bounds.max[k]);
            }
            const auto recentre = [outCentre](Mesh& mesh) {
                for (Vertex& vertex : mesh.vertices)
                {
                    for (int k = 0; k < 3; ++k)
                    {
                        vertex.position[k] -= outCentre[k];
                    }
                }
            };

            std::vector<Source> sources;
            Mesh solidCap = MakeEmptyMesh();
            for (const Source& source : piece.sources)
            {
                Mesh mesh = *source.mesh;
                recentre(mesh);
                if (options.capMaterial == SliceCapMaterial::Solid)
                {
                    // Split tagged triangles (all three vertices are cap vertices) into the cap mesh.
                    Mesh surface = MakeEmptyMesh();
                    surface.vertices = mesh.vertices;
                    for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3)
                    {
                        const uint32_t a = mesh.indices[t];
                        const uint32_t b = mesh.indices[t + 1];
                        const uint32_t c = mesh.indices[t + 2];
                        const bool tagged = mesh.vertices[a].color[3] < 0.0f && mesh.vertices[b].color[3] < 0.0f
                                         && mesh.vertices[c].color[3] < 0.0f;
                        if (tagged)
                        {
                            const uint32_t base = static_cast<uint32_t>(solidCap.vertices.size());
                            for (uint32_t index : { a, b, c })
                            {
                                Vertex vertex = mesh.vertices[index];
                                vertex.color[3] = 1.0f;
                                solidCap.vertices.push_back(vertex);
                            }
                            solidCap.indices.insert(solidCap.indices.end(), { base, base + 1, base + 2 });
                        }
                        else
                        {
                            surface.indices.insert(surface.indices.end(), { a, b, c });
                        }
                    }
                    for (Vertex& vertex : surface.vertices)
                    {
                        vertex.color[3] = vertex.color[3] < 0.0f ? 1.0f : vertex.color[3];
                    }
                    mesh = std::move(surface);
                }
                if (mesh.indices.empty())
                {
                    continue;
                }
                triangles += TriangleCount(mesh);
                Source finished = source;
                finished.mesh = std::make_shared<const Mesh>(std::move(mesh));
                sources.push_back(std::move(finished));
            }
            if (!solidCap.indices.empty() && !piece.sources.empty())
            {
                triangles += TriangleCount(solidCap);
                Source cap = piece.sources.front();
                cap.mesh = std::make_shared<const Mesh>(std::move(solidCap));
                cap.albedoTexture.reset();
                cap.occlusionTexture.reset();
                cap.normalTexture.reset();
                cap.emissiveTexture.reset();
                cap.usesMetallicRoughnessTexture = false;
                for (int k = 0; k < 3; ++k)
                {
                    cap.material.baseColor[k] = options.capColor[k];
                    cap.material.emissive[k] = 0.0f;
                }
                cap.material.baseColor[3] = 1.0f;
                // glTF often keeps metallic in the texture with metallicFactor 1; without the texture that
                // reads as bare metal (black without IBL), so a solid cap is a rough dielectric.
                cap.material.metallic = 0.0f;
                cap.material.roughness = 0.8f;
                sources.push_back(std::move(cap));
            }
            return sources;
        }

        // pieces[0] replaces the model's meshes, the others become new StaticModels. worldOffsets: one per piece.
        void BuildPieces(ApplicationCore& app, StaticModel& model, const std::vector<Piece>& pieces,
                         const std::vector<std::array<float, 3>>& worldOffsets, const StaticModelSliceOptions& options,
                         StaticModelSliceReport& report)
        {
            if (app.IsRendererReady())
            {
                // The old meshes' buffers may still be read by frames in flight (as in EditorSceneEditor::Destroy).
                Internal::RendererAccess::Get(app).WaitForGPU();
            }
            float modelMatrix[16];
            std::copy(model.MeshComponentRef().GetModelMatrix(), model.MeshComponentRef().GetModelMatrix() + 16, modelMatrix);
            for (size_t i = 0; i < pieces.size(); ++i)
            {
                float centre[3];
                std::vector<Source> sources = FinishPiece(pieces[i], options, centre, report.triangles);
                StaticModel* target = i == 0 ? &model : app.CreateStaticModel();
                if (target == nullptr)
                {
                    continue;
                }
                // Row vectors: x_w = (x + c) * M = x * (T(c) * M).
                float translation[16];
                Math::Identity4x4(translation);
                translation[12] = centre[0];
                translation[13] = centre[1];
                translation[14] = centre[2];
                float matrix[16];
                Math::Mul4x4(translation, modelMatrix, matrix);
                for (int k = 0; k < 3; ++k)
                {
                    matrix[12 + k] += worldOffsets[i][k];
                }
                MeshComponent& component = target->MeshComponentRef();
                component.AdoptGeneratedMeshes(std::move(sources));
                component.SetModelMatrix(matrix);
                report.pieces.push_back(target);
            }
            app.InvalidateRenderObjects();
        }
    }

    bool CanSliceStaticModel(const StaticModel& model, std::string* reason)
    {
        const auto fail = [reason](const char* why) {
            if (reason != nullptr)
            {
                *reason = why;
            }
            return false;
        };
        const MeshComponent& component = model.MeshComponentRef();
        if (component.GetLoadState() == MeshComponent::MeshLoadState::Loading)
        {
            return fail("the model is still loading");
        }
        if (!component.GetInstanceTransforms().empty())
        {
            return fail("instanced models ([instance] placements) cannot be sliced");
        }
        bool anyTriangle = false;
        for (const Source& source : component.GetStaticMeshSources())
        {
            if (source.dynamicVertices)
            {
                return fail("the model has dynamic-vertex meshes (their CPU copy is not what is drawn)");
            }
            anyTriangle |= source.mesh && TriangleCount(*source.mesh) > 0;
        }
        if (!anyTriangle)
        {
            return fail("the model has no triangles");
        }
        return true;
    }

    bool StaticModelWorldCentre(const StaticModel& model, float outCentre[3])
    {
        const MeshComponent& component = model.MeshComponentRef();
        float boundsMin[3];
        float boundsMax[3];
        if (!component.ComputeLocalBounds(boundsMin, boundsMax))
        {
            return false;
        }
        const float centre[3] = { 0.5f * (boundsMin[0] + boundsMax[0]), 0.5f * (boundsMin[1] + boundsMax[1]),
                                  0.5f * (boundsMin[2] + boundsMax[2]) };
        Math::TransformPoint(component.GetModelMatrix(), centre, outCentre);
        return true;
    }

    bool SliceStaticModel(ApplicationCore& app, StaticModel& model, const float worldPoint[3], const float worldNormal[3],
                          const StaticModelSliceOptions& options, StaticModelSliceReport& report)
    {
        report = StaticModelSliceReport{};
        const auto start = std::chrono::steady_clock::now();
        if (!CanSliceStaticModel(model, &report.error))
        {
            return false;
        }
        SlicePlane plane;
        if (!ComponentPlane(model.MeshComponentRef().GetModelMatrix(), worldPoint, worldNormal, plane))
        {
            report.error = "the plane normal is zero or the model matrix is singular";
            return false;
        }
        Piece positive;
        Piece negative;
        if (!CutPiece(BakeModel(model), plane, options, positive, negative, report.stats))
        {
            report.error = "the plane does not cut the model (one side is empty)";
            return false;
        }
        report.cuts = 1;
        float normal[3] = { worldNormal[0], worldNormal[1], worldNormal[2] };
        Normalize3(normal);
        const float half = 0.5f * options.gap;
        const std::vector<std::array<float, 3>> offsets = {
            { normal[0] * half, normal[1] * half, normal[2] * half },
            { -normal[0] * half, -normal[1] * half, -normal[2] * half },
        };
        BuildPieces(app, model, { std::move(positive), std::move(negative) }, offsets, options, report);
        report.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return true;
    }

    bool FractureStaticModel(ApplicationCore& app, StaticModel& model, const StaticModelFractureOptions& options,
                             StaticModelSliceReport& report)
    {
        report = StaticModelSliceReport{};
        const auto start = std::chrono::steady_clock::now();
        if (options.pieces < 2)
        {
            report.error = "pieces must be at least 2";
            return false;
        }
        if (!CanSliceStaticModel(model, &report.error))
        {
            return false;
        }

        std::vector<Piece> pieces{ BakeModel(model) };
        std::mt19937 random(options.seed);
        std::uniform_real_distribution<float> unit(0.0f, 1.0f);
        constexpr int ATTEMPTS = 8;
        while (pieces.size() < options.pieces)
        {
            size_t largest = 0;
            float largestVolume = -1.0f;
            for (size_t i = 0; i < pieces.size(); ++i)
            {
                const float volume = PieceBounds(pieces[i]).Volume();
                if (volume > largestVolume)
                {
                    largestVolume = volume;
                    largest = i;
                }
            }
            const Bounds bounds = PieceBounds(pieces[largest]);
            bool cut = false;
            for (int attempt = 0; attempt < ATTEMPTS && !cut; ++attempt)
            {
                // Uniform direction: z uniform in [-1, 1], azimuth uniform (Archimedes' hat-box theorem).
                const float z = 2.0f * unit(random) - 1.0f;
                const float azimuth = 6.28318530718f * unit(random);
                const float r = std::sqrt((std::max)(0.0f, 1.0f - z * z));
                SlicePlane plane;
                plane.normal[0] = r * std::cos(azimuth);
                plane.normal[1] = r * std::sin(azimuth);
                plane.normal[2] = z;
                float point[3];
                for (int k = 0; k < 3; ++k)
                {
                    const float extent = bounds.max[k] - bounds.min[k];
                    point[k] = 0.5f * (bounds.min[k] + bounds.max[k]) + options.jitter * extent * (unit(random) - 0.5f);
                }
                plane.distance = plane.normal[0] * point[0] + plane.normal[1] * point[1] + plane.normal[2] * point[2];
                Piece positive;
                Piece negative;
                if (CutPiece(pieces[largest], plane, options.slice, positive, negative, report.stats))
                {
                    pieces[largest] = std::move(positive);
                    pieces.push_back(std::move(negative));
                    ++report.cuts;
                    cut = true;
                }
            }
            if (!cut)
            {
                break;  // the largest piece cannot be split any more (degenerate); keep what we have
            }
        }
        if (pieces.size() < 2)
        {
            report.error = "no plane split the model";
            return false;
        }

        // Explode: push each piece away from the model's box centre, in world space.
        const float* modelMatrix = model.MeshComponentRef().GetModelMatrix();
        Bounds whole;
        for (const Piece& piece : pieces)
        {
            const Bounds b = PieceBounds(piece);
            whole.Add(b.min);
            whole.Add(b.max);
        }
        float wholeCentre[3];
        for (int k = 0; k < 3; ++k)
        {
            wholeCentre[k] = 0.5f * (whole.min[k] + whole.max[k]);
        }
        float wholeWorld[3];
        Math::TransformPoint(modelMatrix, wholeCentre, wholeWorld);
        std::vector<std::array<float, 3>> offsets(pieces.size(), { 0.0f, 0.0f, 0.0f });
        if (options.explode != 0.0f)
        {
            for (size_t i = 0; i < pieces.size(); ++i)
            {
                const Bounds b = PieceBounds(pieces[i]);
                const float centre[3] = { 0.5f * (b.min[0] + b.max[0]), 0.5f * (b.min[1] + b.max[1]), 0.5f * (b.min[2] + b.max[2]) };
                float world[3];
                Math::TransformPoint(modelMatrix, centre, world);
                float direction[3] = { world[0] - wholeWorld[0], world[1] - wholeWorld[1], world[2] - wholeWorld[2] };
                Normalize3(direction);
                for (int k = 0; k < 3; ++k)
                {
                    offsets[i][k] = direction[k] * options.explode;
                }
            }
        }
        BuildPieces(app, model, pieces, offsets, options.slice, report);
        report.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return true;
    }

    bool CutStaticModelByStroke(ApplicationCore& app, StaticModel& model, const StaticModelStrokeCut& stroke,
                                const StaticModelSliceOptions& options, StaticModelSliceReport& report)
    {
        report = StaticModelSliceReport{};
        const auto start = std::chrono::steady_clock::now();
        if (!CanSliceStaticModel(model, &report.error))
        {
            return false;
        }
        const float* modelMatrix = model.MeshComponentRef().GetModelMatrix();
        float inverse[16];
        if (!Math::Invert4x4(modelMatrix, inverse))
        {
            report.error = "the model matrix is singular";
            return false;
        }
        // World -> component space: points by M^-1, directions by its linear part (row vectors).
        Renderer::Geometry::StrokeCutter cutter;
        Math::TransformPoint(inverse, stroke.eye, cutter.eye);
        const auto direction = [&inverse](const float in[3], float out[3]) {
            for (int k = 0; k < 3; ++k)
            {
                out[k] = in[0] * inverse[0 * 4 + k] + in[1] * inverse[1 * 4 + k] + in[2] * inverse[2 * 4 + k];
            }
        };
        direction(stroke.right, cutter.right);
        direction(stroke.up, cutter.up);
        direction(stroke.forward, cutter.forward);

        const Piece piece = BakeModel(model);
        std::vector<const Mesh*> meshes;
        for (const Source& source : piece.sources)
        {
            meshes.push_back(source.mesh.get());
        }
        cutter.points = stroke.points;
        if (!stroke.closed)
        {
            float boundsMin[2];
            float boundsMax[2];
            if (!Renderer::Geometry::StrokeProjectedBounds(meshes, cutter, boundsMin, boundsMax))
            {
                report.error = "the model is behind the view";
                return false;
            }
            if (!Renderer::Geometry::CloseOpenStroke(stroke.points, boundsMin, boundsMax, cutter.points))
            {
                report.error = "an open stroke needs at least 2 distinct points";
                return false;
            }
        }
        Renderer::Geometry::StrokeCutSettings settings;
        settings.caps = options.caps;
        settings.capUvScale = options.capUvScale;
        Renderer::Geometry::StrokeCutResult result;
        if (!Renderer::Geometry::CutMeshesByStroke(meshes, cutter, settings, result))
        {
            report.error = result.error;
            return false;
        }

        // Each side keeps the sources that have triangles there; its cap joins the first (as in CutPiece).
        const auto assemble = [&](std::vector<Mesh>& parts, Mesh& cap, Piece& out) {
            std::vector<Mesh> meshesOfSide;
            std::vector<const Source*> sourcesOfSide;
            for (size_t i = 0; i < parts.size(); ++i)
            {
                if (!parts[i].indices.empty())
                {
                    meshesOfSide.push_back(std::move(parts[i]));
                    sourcesOfSide.push_back(&piece.sources[i]);
                }
            }
            if (meshesOfSide.empty())
            {
                return;
            }
            if (!cap.indices.empty())
            {
                if (options.capMaterial == SliceCapMaterial::Solid)
                {
                    for (Vertex& vertex : cap.vertices)
                    {
                        vertex.color[3] = CAP_TAG_ALPHA;
                    }
                }
                AppendMesh(meshesOfSide.front(), cap);
            }
            for (size_t i = 0; i < meshesOfSide.size(); ++i)
            {
                Source source = *sourcesOfSide[i];
                source.mesh = std::make_shared<const Mesh>(std::move(meshesOfSide[i]));
                out.sources.push_back(std::move(source));
            }
        };
        Piece inside;
        Piece outside;
        assemble(result.inside, result.insideCap, inside);
        assemble(result.outside, result.outsideCap, outside);
        if (inside.sources.empty())
        {
            report.error = "the stroke does not cut the model (nothing inside it)";
            return false;
        }
        if (outside.sources.empty())
        {
            report.error = "the stroke encloses the whole model";
            return false;
        }
        report.stats = result.stats.cut;
        report.failedTriangles = result.stats.failedTriangles;
        report.oddRays = result.stats.oddRays;
        report.cuts = 1;

        float toward[3] = { -stroke.forward[0], -stroke.forward[1], -stroke.forward[2] };
        Normalize3(toward);
        const std::vector<std::array<float, 3>> offsets = {
            { 0.0f, 0.0f, 0.0f },
            { toward[0] * options.gap, toward[1] * options.gap, toward[2] * options.gap },
        };
        BuildPieces(app, model, { std::move(outside), std::move(inside) }, offsets, options, report);
        report.milliseconds = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return true;
    }

    bool BuildStrokeCutFromViewPixels(const Renderer::RenderCameraProxy& camera, float width, float height,
                                      const std::vector<float>& pixels, bool closed, StaticModelStrokeCut& out)
    {
        if (!(width > 0.0f) || !(height > 0.0f))
        {
            return false;
        }
        out = StaticModelStrokeCut{};
        // Same ray as MakeEditorPickRay (PerspectiveViewRay): view = ((sx - p8) / p0, (sy - p9) / p5, 1),
        // so the off-centre terms fold into forward and the cone stays linear in (sx, sy).
        const float* proj = camera.projection;
        for (int k = 0; k < 3; ++k)
        {
            out.eye[k] = camera.cameraPosition[k];
            out.right[k] = camera.cameraRight[k] / proj[0];
            out.up[k] = camera.cameraUp[k] / proj[5];
            out.forward[k] = camera.cameraForward[k] - proj[8] * out.right[k] - proj[9] * out.up[k];
        }
        for (size_t i = 0; i + 1 < pixels.size(); i += 2)
        {
            out.points.push_back(2.0f * pixels[i] / width - 1.0f);
            out.points.push_back(1.0f - 2.0f * pixels[i + 1] / height);
        }
        out.closed = closed;
        return true;
    }
}
