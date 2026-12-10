#include "Renderer/Toon/OutlineNormalBuilder.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <unordered_map>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        using Float3 = std::array<float, 3>;

        Float3 Sub(const float* a, const float* b) { return { a[0] - b[0], a[1] - b[1], a[2] - b[2] }; }
        float Dot(const Float3& a, const Float3& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
        Float3 Cross(const Float3& a, const Float3& b)
        {
            return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
        }
        float Length(const Float3& a) { return std::sqrt(Dot(a, a)); }

        struct CellKey
        {
            int64_t x, y, z;
            bool operator==(const CellKey& o) const { return x == o.x && y == o.y && z == o.z; }
        };
        struct CellKeyHash
        {
            size_t operator()(const CellKey& k) const
            {
                return static_cast<size_t>(k.x * 73856093ll ^ k.y * 19349663ll ^ k.z * 83492791ll);
            }
        };

        // Interior angle at corner a of triangle (a, b, c); 0 when an edge is degenerate.
        float CornerAngle(const float* a, const float* b, const float* c)
        {
            const Float3 ab = Sub(b, a);
            const Float3 ac = Sub(c, a);
            const float lengths = Length(ab) * Length(ac);
            if (lengths <= 1e-20f) {
                return 0.0f;
            }
            const float cosine = Dot(ab, ac) / lengths;
            return std::acos(cosine < -1.0f ? -1.0f : (cosine > 1.0f ? 1.0f : cosine));
        }
    }

    std::vector<Float3> BuildOutlineNormals(const Mesh& mesh, float weldTolerance)
    {
        const size_t vertexCount = mesh.vertices.size();
        std::vector<Float3> out(vertexCount);
        for (size_t i = 0; i < vertexCount; ++i) {
            out[i] = { mesh.vertices[i].normal[0], mesh.vertices[i].normal[1], mesh.vertices[i].normal[2] };
        }
        if (vertexCount == 0) {
            return out;
        }

        // Weld: vertex -> group of vertices that share a (quantised) position.
        const float invCell = 1.0f / (weldTolerance > 0.0f ? weldTolerance : 1e-5f);
        std::unordered_map<CellKey, uint32_t, CellKeyHash> groupOfCell;
        groupOfCell.reserve(vertexCount);
        std::vector<uint32_t> group(vertexCount);
        for (size_t i = 0; i < vertexCount; ++i) {
            const float* p = mesh.vertices[i].position;
            const CellKey key{ static_cast<int64_t>(std::llround(p[0] * invCell)),
                               static_cast<int64_t>(std::llround(p[1] * invCell)),
                               static_cast<int64_t>(std::llround(p[2] * invCell)) };
            const auto inserted = groupOfCell.emplace(key, static_cast<uint32_t>(groupOfCell.size()));
            group[i] = inserted.first->second;
        }

        // Angle-weighted face normals summed per group.
        std::vector<Float3> sum(groupOfCell.size(), Float3{ 0.0f, 0.0f, 0.0f });
        const auto addTriangle = [&](uint32_t i0, uint32_t i1, uint32_t i2) {
            if (i0 >= vertexCount || i1 >= vertexCount || i2 >= vertexCount) {
                return;
            }
            const float* p0 = mesh.vertices[i0].position;
            const float* p1 = mesh.vertices[i1].position;
            const float* p2 = mesh.vertices[i2].position;
            Float3 n = Cross(Sub(p1, p0), Sub(p2, p0));
            const float length = Length(n);
            if (length <= 1e-20f) {
                return;
            }
            n = { n[0] / length, n[1] / length, n[2] / length };
            // The sign of the cross product depends on the winding convention (front faces are clockwise
            // in this engine). Orient the face normal by the shading normals of its corners instead.
            const float* s0 = mesh.vertices[i0].normal;
            const float* s1 = mesh.vertices[i1].normal;
            const float* s2 = mesh.vertices[i2].normal;
            const Float3 shading{ s0[0] + s1[0] + s2[0], s0[1] + s1[1] + s2[1], s0[2] + s1[2] + s2[2] };
            if (Dot(n, shading) < 0.0f) {
                n = { -n[0], -n[1], -n[2] };
            }
            const uint32_t corners[3] = { i0, i1, i2 };
            const float angles[3] = { CornerAngle(p0, p1, p2), CornerAngle(p1, p2, p0), CornerAngle(p2, p0, p1) };
            for (int c = 0; c < 3; ++c) {
                Float3& s = sum[group[corners[c]]];
                s[0] += n[0] * angles[c];
                s[1] += n[1] * angles[c];
                s[2] += n[2] * angles[c];
            }
        };
        if (mesh.HasIndices()) {
            for (size_t t = 0; t + 2 < mesh.indices.size(); t += 3) {
                addTriangle(mesh.indices[t], mesh.indices[t + 1], mesh.indices[t + 2]);
            }
        } else {
            for (size_t t = 0; t + 2 < vertexCount; t += 3) {
                addTriangle(static_cast<uint32_t>(t), static_cast<uint32_t>(t + 1), static_cast<uint32_t>(t + 2));
            }
        }

        for (size_t i = 0; i < vertexCount; ++i) {
            const Float3& s = sum[group[i]];
            const float length = Length(s);
            if (length > 1e-12f) {
                out[i] = { s[0] / length, s[1] / length, s[2] / length };
            }
        }
        return out;
    }

    std::string RunOutlineNormalSelfTest()
    {
        // Unit cube with split normals: 6 faces x 4 vertices, every corner duplicated 3 times.
        static const float faceNormals[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
        Mesh cube;
        cube.vertices.clear();
        cube.indices.clear();
        for (int f = 0; f < 6; ++f) {
            const float* n = faceNormals[f];
            // Two tangent axes for this face (uu, v); winding is irrelevant to the check.
            const float uu[3] = { std::fabs(n[0]) > 0.5f ? 0.0f : 1.0f, std::fabs(n[0]) > 0.5f ? 1.0f : 0.0f, 0.0f };
            const float v[3] = { n[1] * uu[2] - n[2] * uu[1], n[2] * uu[0] - n[0] * uu[2], n[0] * uu[1] - n[1] * uu[0] };
            const uint32_t base = static_cast<uint32_t>(cube.vertices.size());
            const float signs[4][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, 1 } };
            for (const auto& s : signs) {
                Vertex vertex{};
                for (int k = 0; k < 3; ++k) {
                    vertex.position[k] = 0.5f * (n[k] + s[0] * uu[k] + s[1] * v[k]);
                    vertex.normal[k] = n[k];
                }
                cube.vertices.push_back(vertex);
            }
            cube.indices.insert(cube.indices.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
        }

        const std::vector<Float3> normals = BuildOutlineNormals(cube);
        int checks = 0;
        const float expected = 1.0f / std::sqrt(3.0f);
        for (size_t i = 0; i < cube.vertices.size(); ++i) {
            for (int k = 0; k < 3; ++k) {
                const float want = cube.vertices[i].position[k] > 0.0f ? expected : -expected;
                if (std::fabs(normals[i][k] - want) > 1e-5f) {
                    char line[160];
                    std::snprintf(line, sizeof(line), "FAIL vertex %zu axis %d: %.6f want %.6f", i, k, normals[i][k], want);
                    return line;
                }
            }
            ++checks;
        }

        // A mesh with no shared positions keeps its own normals.
        Mesh quad;
        const std::vector<Float3> quadNormals = BuildOutlineNormals(quad);
        for (size_t i = 0; i < quad.vertices.size(); ++i) {
            if (std::fabs(quadNormals[i][2] - 1.0f) > 1e-6f) {
                return "FAIL quad normal changed";
            }
            ++checks;
        }
        return "ok checks=" + std::to_string(checks);
    }
}
