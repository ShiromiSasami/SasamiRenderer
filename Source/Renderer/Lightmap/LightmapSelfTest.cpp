#include "Renderer/Lightmap/LightmapSelfTest.h"

#include "Renderer/Lightmap/LightmapTexelBake.h"
#include "Renderer/Lightmap/LightmapUnwrap.h"

#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>

namespace SasamiEngine::inline Renderer::Lightmap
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

        // Unit cube centred at the origin, 4 vertices per face (split normals), 12 triangles.
        Mesh MakeCube()
        {
            Mesh mesh;
            mesh.vertices.clear();
            mesh.indices.clear();
            const float n[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
            for (const auto& face : n) {
                // Two tangent axes perpendicular to the face normal.
                const float u[3] = { std::abs(face[1]) + std::abs(face[2]) > 0.0f ? 1.0f : 0.0f, 0.0f,
                                     std::abs(face[0]) > 0.0f ? 1.0f : 0.0f };
                const float w[3] = { face[1] * u[2] - face[2] * u[1], face[2] * u[0] - face[0] * u[2], face[0] * u[1] - face[1] * u[0] };
                const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
                const float corners[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
                for (const auto& c : corners) {
                    mesh.vertices.push_back(MakeVertex(0.5f * (face[0] + c[0] * u[0] + c[1] * w[0]),
                                                       0.5f * (face[1] + c[0] * u[1] + c[1] * w[1]),
                                                       0.5f * (face[2] + c[0] * u[2] + c[1] * w[2]),
                                                       face[0], face[1], face[2]));
                }
                const uint32_t quad[6] = { 0, 1, 2, 0, 2, 3 };
                for (uint32_t q : quad)
                    mesh.indices.push_back(base + q);
            }
            return mesh;
        }

        // size x size plane on XZ, `cells` quads per side, shared vertices, normal +Y.
        Mesh MakePlane(float size, uint32_t cells)
        {
            Mesh mesh;
            mesh.vertices.clear();
            mesh.indices.clear();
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

        double WorldArea(const LightmapUnwrapInput& input)
        {
            double sum = 0.0;
            const Mesh& mesh = *input.mesh;
            for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                double p[3][3];
                for (int k = 0; k < 3; ++k) {
                    const float* v = mesh.vertices[mesh.indices[t + k]].position;
                    for (int c = 0; c < 3; ++c)
                        p[k][c] = v[0] * input.objectToWorld[c] + v[1] * input.objectToWorld[4 + c]
                                + v[2] * input.objectToWorld[8 + c] + input.objectToWorld[12 + c];
                }
                const double e1[3] = { p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2] };
                const double e2[3] = { p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2] };
                const double cx = e1[1] * e2[2] - e1[2] * e2[1];
                const double cy = e1[2] * e2[0] - e1[0] * e2[2];
                const double cz = e1[0] * e2[1] - e1[1] * e2[0];
                sum += 0.5 * std::sqrt(cx * cx + cy * cy + cz * cz);
            }
            return sum;
        }

        double UvTexelArea(const LightmapMeshLayout& layout, uint32_t width, uint32_t height)
        {
            double sum = 0.0;
            for (size_t t = 0; t + 2 < layout.indices.size(); t += 3) {
                const float* a = &layout.uv2[layout.indices[t + 0] * 2];
                const float* b = &layout.uv2[layout.indices[t + 1] * 2];
                const float* c = &layout.uv2[layout.indices[t + 2] * 2];
                const double area = ((static_cast<double>(b[0]) - a[0]) * (static_cast<double>(c[1]) - a[1])
                                   - (static_cast<double>(b[1]) - a[1]) * (static_cast<double>(c[0]) - a[0]))
                                   * width * height;
                sum += 0.5 * std::abs(area);
            }
            return sum;
        }
    }

    std::string RunLightmapSelfTest()
    {
        int checks = 0;
        std::ostringstream fail;
        auto check = [&](bool ok, const char* name, const std::string& detail = std::string()) {
            if (!ok && fail.str().empty())
                fail << "FAIL " << name << (detail.empty() ? "" : " ") << detail;
            ++checks;
            return ok;
        };

        const Mesh cube = MakeCube();
        const Mesh plane = MakePlane(3.0f, 6);

        std::vector<LightmapUnwrapInput> inputs(3);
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

        LightmapUnwrapSettings settings;
        settings.texelsPerUnit = 16.0f;
        settings.padding = 2;

        LightmapAtlasLayout layout;
        std::string error;
        const bool unwrapped = UnwrapLightmapAtlas(inputs, settings, layout, &error);
        if (!check(unwrapped, "unwrap", error))
            return fail.str();
        check(layout.width > 0 && layout.height > 0 && layout.meshes.size() == inputs.size(), "layout.size");
        check(std::abs(layout.texelsPerUnit - settings.texelsPerUnit) < 1e-4f, "layout.tpu");

        // Per mesh: indices/xref in range, uv inside the page, faces keep their order and corners.
        bool ranges = true;
        bool uvInside = true;
        bool facesKept = true;
        for (size_t m = 0; m < inputs.size(); ++m) {
            const Mesh& source = *inputs[m].mesh;
            const LightmapMeshLayout& meshLayout = layout.meshes[m];
            ranges = ranges && meshLayout.indices.size() == source.indices.size()
                   && meshLayout.uv2.size() == meshLayout.sourceVertex.size() * 2;
            for (uint32_t s : meshLayout.sourceVertex)
                ranges = ranges && s < source.vertices.size();
            for (uint32_t i : meshLayout.indices)
                ranges = ranges && i < meshLayout.sourceVertex.size();
            for (float u : meshLayout.uv2)
                uvInside = uvInside && u >= 0.0f && u <= 1.0f;
            if (!ranges)
                break;
            for (size_t i = 0; i < source.indices.size(); ++i) {
                const float* a = source.vertices[source.indices[i]].position;
                const float* b = source.vertices[meshLayout.sourceVertex[meshLayout.indices[i]]].position;
                facesKept = facesKept && std::memcmp(a, b, sizeof(float) * 3) == 0;
            }
        }
        if (!check(ranges, "layout.ranges"))
            return fail.str();
        check(uvInside, "layout.uvInside");
        check(facesKept, "layout.facesKept");

        // The new vertex order lines up with the UV2 stream.
        const Mesh reordered = BuildLightmapVertexOrder(cube, layout.meshes[0]);
        check(reordered.vertices.size() * 2 == layout.meshes[0].uv2.size()
              && reordered.indices == layout.meshes[0].indices, "reorder.stream");

        // Texel density: UV area in texels / (world area * tpu^2) ~ 1 for planar charts. xatlas
        // rounds chart extents to whole texels, so the 48-texel plane can come out 49 wide (2.1%).
        double worstDensity = 0.0;
        for (size_t m = 0; m < inputs.size(); ++m) {
            const double expected = WorldArea(inputs[m]) * settings.texelsPerUnit * settings.texelsPerUnit;
            const double actual = UvTexelArea(layout.meshes[m], layout.width, layout.height);
            worstDensity = std::max(worstDensity, std::abs(actual / expected - 1.0));
        }
        check(worstDensity < 0.05, "density", "worst=" + std::to_string(worstDensity));

        // Same input twice -> same layout bit for bit.
        LightmapAtlasLayout again;
        bool deterministic = UnwrapLightmapAtlas(inputs, settings, again, nullptr)
                          && again.width == layout.width && again.height == layout.height;
        for (size_t m = 0; deterministic && m < inputs.size(); ++m) {
            deterministic = again.meshes[m].indices == layout.meshes[m].indices
                         && again.meshes[m].sourceVertex == layout.meshes[m].sourceVertex
                         && std::memcmp(again.meshes[m].uv2.data(), layout.meshes[m].uv2.data(),
                                        layout.meshes[m].uv2.size() * sizeof(float)) == 0;
        }
        check(deterministic, "deterministic");

        // Error path: a mesh without indices is refused.
        {
            Mesh noIndices = cube;
            noIndices.indices.clear();
            std::vector<LightmapUnwrapInput> bad(1);
            bad[0].mesh = &noIndices;
            LightmapAtlasLayout ignored;
            check(!UnwrapLightmapAtlas(bad, settings, ignored, nullptr), "reject.noIndices");
        }

        // ---- texel position bake ----
        LightmapTexelBakeSettings bakeSettings;
        bakeSettings.dilateTexels = 1;
        LightmapTexelBake bake;
        if (!check(BakeLightmapTexels(inputs, layout, bakeSettings, bake, &error), "bake", error))
            return fail.str();
        check(bake.overlapTexels == 0, "bake.noOverlap", "overlap=" + std::to_string(bake.overlapTexels));
        check(bake.degenerateTriangles == 0, "bake.noDegenerate");

        // Covered texel count ~ UV area (centre sampling; the error is along chart borders).
        double uvArea = 0.0;
        for (const LightmapMeshLayout& meshLayout : layout.meshes)
            uvArea += UvTexelArea(meshLayout, layout.width, layout.height);
        const double coverageRatio = bake.coveredTexels / uvArea;
        check(std::abs(coverageRatio - 1.0) < 0.05, "bake.coverage", "ratio=" + std::to_string(coverageRatio));

        // Every covered texel sits on its triangle's plane, inside its world bounds, with the face normal.
        bool onSurface = true;
        bool normalOk = true;
        double spacingSum = 0.0;
        uint32_t spacingCount = 0;
        for (uint32_t y = 0; y < bake.height; ++y) {
            for (uint32_t x = 0; x < bake.width; ++x) {
                const size_t texel = bake.TexelIndex(x, y);
                if (bake.state[texel] != LightmapTexelState::Covered)
                    continue;
                const LightmapUnwrapInput& input = inputs[bake.mesh[texel]];
                const LightmapMeshLayout& meshLayout = layout.meshes[bake.mesh[texel]];
                double p[3][3];
                for (int k = 0; k < 3; ++k) {
                    const float* v = input.mesh->vertices[meshLayout.sourceVertex[meshLayout.indices[bake.triangle[texel] * 3 + k]]].position;
                    for (int c = 0; c < 3; ++c)
                        p[k][c] = v[0] * input.objectToWorld[c] + v[1] * input.objectToWorld[4 + c]
                                + v[2] * input.objectToWorld[8 + c] + input.objectToWorld[12 + c];
                }
                const double e1[3] = { p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2] };
                const double e2[3] = { p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2] };
                double n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
                const double len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                for (double& c : n)
                    c /= len;
                const float* q = &bake.position[texel * 3];
                const double planeDist = (q[0] - p[0][0]) * n[0] + (q[1] - p[0][1]) * n[1] + (q[2] - p[0][2]) * n[2];
                onSurface = onSurface && std::abs(planeDist) < 1e-4;
                for (int c = 0; c < 3; ++c) {
                    const double lo = std::min({ p[0][c], p[1][c], p[2][c] }) - 1e-4;
                    const double hi = std::max({ p[0][c], p[1][c], p[2][c] }) + 1e-4;
                    onSurface = onSurface && q[c] >= lo && q[c] <= hi;
                }
                const float* bn = &bake.normal[texel * 3];
                normalOk = normalOk && std::abs(bn[0] * n[0] + bn[1] * n[1] + bn[2] * n[2]) > 0.9999;

                // World distance between horizontal neighbours on the same triangle ~ 1 / tpu.
                if (x + 1 < bake.width) {
                    const size_t right = texel + 1;
                    if (bake.state[right] == LightmapTexelState::Covered && bake.mesh[right] == bake.mesh[texel]
                        && bake.triangle[right] == bake.triangle[texel]) {
                        const float* r = &bake.position[right * 3];
                        spacingSum += std::sqrt((r[0] - q[0]) * (r[0] - q[0]) + (r[1] - q[1]) * (r[1] - q[1]) + (r[2] - q[2]) * (r[2] - q[2]));
                        ++spacingCount;
                    }
                }
            }
        }
        check(onSurface, "bake.onSurface");
        check(normalOk, "bake.normal");
        const double spacing = spacingCount ? spacingSum / spacingCount * settings.texelsPerUnit : 0.0;
        check(spacingCount > 0 && std::abs(spacing - 1.0) < 0.05, "bake.spacing", "spacing*tpu=" + std::to_string(spacing));

        // Gutter: after one dilation pass no empty texel touches a covered one.
        bool gutterFilled = bake.dilatedTexels > 0;
        for (uint32_t y = 0; y < bake.height && gutterFilled; ++y) {
            for (uint32_t x = 0; x < bake.width; ++x) {
                if (bake.state[bake.TexelIndex(x, y)] != LightmapTexelState::Empty)
                    continue;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const int nx = static_cast<int>(x) + dx;
                        const int ny = static_cast<int>(y) + dy;
                        if (nx < 0 || ny < 0 || nx >= static_cast<int>(bake.width) || ny >= static_cast<int>(bake.height))
                            continue;
                        if (bake.state[bake.TexelIndex(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny))] == LightmapTexelState::Covered)
                            gutterFilled = false;
                    }
                }
            }
        }
        check(gutterFilled, "bake.gutter");

        if (!fail.str().empty())
            return fail.str();

        std::ostringstream out;
        out << std::fixed << std::setprecision(4)
            << "OK checks=" << checks << " page=" << layout.width << "x" << layout.height
            << " charts=" << layout.chartCount << " util=" << layout.utilization
            << " covered=" << bake.coveredTexels << " dilated=" << bake.dilatedTexels
            << " coverage=" << coverageRatio << " density=" << worstDensity << " spacing=" << spacing;
        return out.str();
    }
}
