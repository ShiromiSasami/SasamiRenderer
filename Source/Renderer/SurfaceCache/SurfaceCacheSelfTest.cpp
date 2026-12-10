#include "Renderer/SurfaceCache/SurfaceCacheSelfTest.h"

#include "Renderer/SurfaceCache/MeshCards.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace SasamiEngine::inline Renderer::SurfaceCache
{
    namespace
    {
        Vertex MakeVertex(float x, float y, float z, float nx, float ny, float nz)
        {
            Vertex v{};
            v.position[0] = x; v.position[1] = y; v.position[2] = z;
            v.normal[0] = nx; v.normal[1] = ny; v.normal[2] = nz;
            v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
            return v;
        }

        // Axis-aligned cube of half extent `half` centred at the origin, 4 vertices per face,
        // appended to `mesh`.
        void AppendCube(Mesh& mesh, float half)
        {
            const float n[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
            for (const auto& face : n) {
                const float u[3] = { std::abs(face[1]) + std::abs(face[2]) > 0.0f ? 1.0f : 0.0f, 0.0f,
                                     std::abs(face[0]) > 0.0f ? 1.0f : 0.0f };
                const float w[3] = { face[1] * u[2] - face[2] * u[1], face[2] * u[0] - face[0] * u[2], face[0] * u[1] - face[1] * u[0] };
                const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
                const float corners[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
                for (const auto& c : corners) {
                    mesh.vertices.push_back(MakeVertex(half * (face[0] + c[0] * u[0] + c[1] * w[0]),
                                                       half * (face[1] + c[0] * u[1] + c[1] * w[1]),
                                                       half * (face[2] + c[0] * u[2] + c[1] * w[2]),
                                                       face[0], face[1], face[2]));
                }
                const uint32_t quad[6] = { 0, 1, 2, 0, 2, 3 };
                for (uint32_t q : quad)
                    mesh.indices.push_back(base + q);
            }
        }

        Mesh MakeEmptyMesh()
        {
            Mesh mesh;
            mesh.vertices.clear();
            mesh.indices.clear();
            return mesh;
        }

        // size x size plane on XZ, `cells` quads per side, normal +Y.
        Mesh MakePlane(float size, uint32_t cells)
        {
            Mesh mesh = MakeEmptyMesh();
            for (uint32_t z = 0; z <= cells; ++z) {
                for (uint32_t x = 0; x <= cells; ++x) {
                    mesh.vertices.push_back(MakeVertex(size * (static_cast<float>(x) / cells - 0.5f), 0.0f,
                                                       size * (static_cast<float>(z) / cells - 0.5f), 0.0f, 1.0f, 0.0f));
                }
            }
            for (uint32_t z = 0; z < cells; ++z) {
                for (uint32_t x = 0; x < cells; ++x) {
                    const uint32_t i0 = z * (cells + 1) + x;
                    const uint32_t i1 = i0 + 1;
                    const uint32_t i2 = i0 + cells + 1;
                    const uint32_t i3 = i2 + 1;
                    const uint32_t quad[6] = { i0, i2, i1, i1, i2, i3 };
                    for (uint32_t q : quad)
                        mesh.indices.push_back(q);
                }
            }
            return mesh;
        }

        bool SameBuild(const MeshCardBuild& a, const MeshCardBuild& b)
        {
            if (a.cards.size() != b.cards.size() || a.pageWidth != b.pageWidth || a.pageHeight != b.pageHeight
                || a.coveredArea != b.coveredArea)
                return false;
            for (size_t i = 0; i < a.cards.size(); ++i) {
                const MeshCard& x = a.cards[i];
                const MeshCard& y = b.cards[i];
                if (x.input != y.input || x.face != y.face || x.width != y.width || x.height != y.height
                    || x.atlasX != y.atlasX || x.atlasY != y.atlasY || x.triangle != y.triangle
                    || std::memcmp(x.depth.data(), y.depth.data(), x.depth.size() * sizeof(float)) != 0)
                    return false;
            }
            return true;
        }
    }

    std::string RunSurfaceCacheSelfTest()
    {
        int checks = 0;
        std::ostringstream fail;
        auto check = [&](bool ok, const char* name, const std::string& detail = std::string()) {
            if (!ok && fail.str().empty())
                fail << "FAIL " << name << (detail.empty() ? "" : " ") << detail;
            ++checks;
            return ok;
        };

        Mesh cube = MakeEmptyMesh();
        AppendCube(cube, 0.5f);
        const Mesh plane = MakePlane(3.0f, 6);
        // A unit cube with a half-size cube inside it: the inner cube is hidden from every box
        // direction, so exactly 6 / (6 + 1.5) = 0.8 of the area is covered.
        Mesh boxInBox = MakeEmptyMesh();
        AppendCube(boxInBox, 0.5f);
        AppendCube(boxInBox, 0.25f);

        std::vector<MeshCardInput> inputs(4);
        inputs[0].mesh = &cube;
        // Cube scaled by 2, turned 30 degrees about Y and moved to x = 5.
        inputs[1].mesh = &cube;
        {
            const float c = std::cos(0.5235988f) * 2.0f;
            const float s = std::sin(0.5235988f) * 2.0f;
            const float m[16] = { c, 0, -s, 0,  0, 2, 0, 0,  s, 0, c, 0,  5, 0, 0, 1 };
            std::memcpy(inputs[1].objectToWorld, m, sizeof(m));
        }
        inputs[2].mesh = &plane;
        inputs[2].objectToWorld[13] = -2.0f;
        inputs[3].mesh = &boxInBox;
        inputs[3].objectToWorld[12] = -5.0f;

        MeshCardSettings settings;
        settings.texelsPerUnit = 16.0f;
        settings.minResolution = 4;
        settings.maxResolution = 64;
        settings.padding = 1;

        MeshCardBuild build;
        std::string error;
        if (!check(BuildMeshCards(inputs, settings, build, &error), "build", error))
            return fail.str();

        // The plane's four side cards are flat; everything else captures something.
        check(build.cards.size() == 20 && build.droppedFlatCards == 4 && build.droppedEmptyCards == 0, "cards.count",
              "cards=" + std::to_string(build.cards.size()) + " flat=" + std::to_string(build.droppedFlatCards)
              + " empty=" + std::to_string(build.droppedEmptyCards));

        // Resolution = ceil(world extent * tpu): 16 for the unit cube, 32 for the scaled one, 48 for
        // the plane; each box face fills its card completely.
        bool resolutionOk = true;
        bool fullOk = true;
        bool planeFaces = true;
        for (const MeshCard& card : build.cards) {
            const uint32_t expected = card.input == 1 ? 32u : card.input == 2 ? 48u : 16u;
            resolutionOk = resolutionOk && card.width == expected && card.height == expected;
            fullOk = fullOk && card.coveredTexels == card.width * card.height;
            if (card.input == 2)
                planeFaces = planeFaces && (card.face == 2 || card.face == 3);
        }
        check(resolutionOk, "cards.resolution");
        check(fullOk, "cards.full");
        check(planeFaces, "cards.planeFaces");

        // Box faces sit on the card plane (depth 0), the reconstructed point lies on the cube, and
        // the triangle that won a texel belongs to the face the card looks at (outer box for 3).
        bool depthZero = true;
        bool onCube = true;
        bool rightFace = true;
        for (const MeshCard& card : build.cards) {
            if (card.input == 2)
                continue;
            const Mesh& mesh = *inputs[card.input].mesh;
            const float faceCoord = card.Positive() ? 0.5f : -0.5f;
            for (uint32_t y = 0; y < card.height; ++y) {
                for (uint32_t x = 0; x < card.width; ++x) {
                    const size_t texel = card.TexelIndex(x, y);
                    depthZero = depthZero && std::abs(card.depth[texel]) < 1e-6f;
                    float p[3];
                    card.TexelLocalPosition(x, y, p);
                    const float m = std::max({ std::abs(p[0]), std::abs(p[1]), std::abs(p[2]) });
                    onCube = onCube && std::abs(m - 0.5f) < 1e-5f;
                    for (int k = 0; k < 3; ++k) {
                        const float* v = mesh.vertices[mesh.indices[card.triangle[texel] * 3 + k]].position;
                        rightFace = rightFace && v[card.Axis()] == faceCoord;
                    }
                }
            }
        }
        check(depthZero, "capture.depth");
        check(onCube, "capture.position");
        check(rightFace, "capture.triangle");

        // Coverage: 1 for the convex inputs, 0.8 for the hidden inner cube.
        check(build.inputCoverage.size() == 4, "coverage.size");
        check(build.inputCoverage[0] > 0.999999 && build.inputCoverage[1] > 0.999999 && build.inputCoverage[2] > 0.999999,
              "coverage.convex");
        check(std::abs(build.inputCoverage[3] - 0.8) < 1e-9, "coverage.hidden", "got=" + std::to_string(build.inputCoverage[3]));

        // Atlas: every card inside the page with its padding, no two padded rectangles overlap.
        const uint64_t overlap = CountAtlasOverlapTexels(build, settings.padding);
        check(overlap == 0, "atlas.overlap", "overlap=" + std::to_string(overlap));
        check(static_cast<uint64_t>(build.pageWidth) * build.pageHeight >= build.cardTexels, "atlas.area");

        // Same input twice -> same cards, capture and placement.
        MeshCardBuild again;
        check(BuildMeshCards(inputs, settings, again, nullptr) && SameBuild(build, again), "deterministic");

        // maxResolution clamps every card; coverage stays complete on the convex inputs.
        {
            MeshCardSettings capped = settings;
            capped.maxResolution = 8;
            MeshCardBuild clamped;
            bool ok = BuildMeshCards(inputs, capped, clamped, nullptr);
            for (const MeshCard& card : clamped.cards)
                ok = ok && card.width == 8 && card.height == 8;
            ok = ok && clamped.inputCoverage[0] > 0.999999 && clamped.inputCoverage[1] > 0.999999
                 && CountAtlasOverlapTexels(clamped, capped.padding) == 0;
            check(ok, "clamp.maxResolution");
        }

        // Error paths.
        {
            Mesh noIndices = cube;
            noIndices.indices.clear();
            std::vector<MeshCardInput> bad(1);
            bad[0].mesh = &noIndices;
            MeshCardBuild ignored;
            check(!BuildMeshCards(bad, settings, ignored, nullptr), "reject.noIndices");

            MeshCardSettings tiny = settings;
            tiny.maxPageSize = 16;
            check(!BuildMeshCards(inputs, tiny, ignored, nullptr), "reject.pageSize");

            MeshCardSettings inverted = settings;
            inverted.minResolution = 32;
            inverted.maxResolution = 8;
            check(!BuildMeshCards(inputs, inverted, ignored, nullptr), "reject.settings");
        }

        if (!fail.str().empty())
            return fail.str();

        std::ostringstream out;
        out << std::fixed << std::setprecision(4)
            << "OK checks=" << checks << " cards=" << build.cards.size()
            << " page=" << build.pageWidth << "x" << build.pageHeight
            << " util=" << static_cast<double>(build.cardTexels) / (static_cast<double>(build.pageWidth) * build.pageHeight)
            << " coverage=" << build.Coverage() << " hidden=" << build.inputCoverage[3];
        return out.str();
    }
}
