#include "Gameplay/TriangleBvh.h"

import Sasami.Common;
#include "Object/StaticModel.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Application::Gameplay
{
    using namespace Renderer::Anim;
    using Math::Mul4x4;

    namespace
    {
        constexpr uint32_t LEAF_TRIANGLES = 4;

        Vec3 Min3(const Vec3& a, const Vec3& b) { return { std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z) }; }
        Vec3 Max3(const Vec3& a, const Vec3& b) { return { std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z) }; }

        bool Overlaps(const Vec3& aLo, const Vec3& aHi, const Vec3& bLo, const Vec3& bHi)
        {
            return aLo.x <= bHi.x && aHi.x >= bLo.x
                && aLo.y <= bHi.y && aHi.y >= bLo.y
                && aLo.z <= bHi.z && aHi.z >= bLo.z;
        }

        float Axis(const Vec3& v, int axis) { return axis == 0 ? v.x : (axis == 1 ? v.y : v.z); }

        Vec3 TransformRowVector(const float* m, const float p[3])
        {
            return { p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12],
                     p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13],
                     p[0] * m[2] + p[1] * m[6] + p[2] * m[10] + m[14] };
        }
    }

    void TriangleBvh::Clear()
    {
        m_triangles.clear();
        m_triLo.clear();
        m_triHi.clear();
        m_order.clear();
        m_nodes.clear();
        m_stats = {};
    }

    void TriangleBvh::Build(std::vector<CollisionTriangle> triangles)
    {
        const TriangleBvhStats kept = m_stats;
        Clear();
        m_stats.skippedModels = kept.skippedModels;
        m_stats.skippedMeshes = kept.skippedMeshes;
        m_stats.degenerate = kept.degenerate;

        m_triangles.reserve(triangles.size());
        for (const CollisionTriangle& t : triangles) {
            // NaN passes the area test (comparisons are false) and would break nth_element's ordering.
            const float areaSq = LengthSq(Cross(t.v1 - t.v0, t.v2 - t.v0));
            if (!std::isfinite(areaSq) || areaSq <= 1e-20f) {
                ++m_stats.degenerate;
                continue;
            }
            m_triangles.push_back(t);
        }

        const uint32_t n = static_cast<uint32_t>(m_triangles.size());
        m_stats.triangles = n;
        if (n == 0) {
            return;
        }
        m_triLo.resize(n);
        m_triHi.resize(n);
        m_order.resize(n);
        for (uint32_t i = 0; i < n; ++i) {
            const CollisionTriangle& t = m_triangles[i];
            m_triLo[i] = Min3(Min3(t.v0, t.v1), t.v2);
            m_triHi[i] = Max3(Max3(t.v0, t.v1), t.v2);
            m_order[i] = i;
        }
        m_nodes.reserve(2 * (n / LEAF_TRIANGLES + 1));
        m_nodes.emplace_back();
        BuildRange(0, 0, n, 1);
        m_stats.nodes = static_cast<uint32_t>(m_nodes.size());
    }

    void TriangleBvh::BuildRange(uint32_t nodeIndex, uint32_t first, uint32_t count, uint32_t depth)
    {
        m_stats.depth = std::max(m_stats.depth, depth);

        Vec3 lo = m_triLo[m_order[first]];
        Vec3 hi = m_triHi[m_order[first]];
        Vec3 cLo = (m_triLo[m_order[first]] + m_triHi[m_order[first]]) * 0.5f;
        Vec3 cHi = cLo;
        for (uint32_t i = first; i < first + count; ++i) {
            const uint32_t t = m_order[i];
            lo = Min3(lo, m_triLo[t]);
            hi = Max3(hi, m_triHi[t]);
            const Vec3 c = (m_triLo[t] + m_triHi[t]) * 0.5f;
            cLo = Min3(cLo, c);
            cHi = Max3(cHi, c);
        }
        m_nodes[nodeIndex].lo = lo;
        m_nodes[nodeIndex].hi = hi;

        const Vec3 extent = cHi - cLo;
        int axis = 0;
        if (extent.y > extent.x) axis = 1;
        if (extent.z > Axis(extent, axis)) axis = 2;

        if (count <= LEAF_TRIANGLES || Axis(extent, axis) <= 0.0f) {
            m_nodes[nodeIndex].first = first;
            m_nodes[nodeIndex].count = count;
            return;
        }

        const uint32_t half = count / 2;
        auto begin = m_order.begin() + first;
        std::nth_element(begin, begin + half, begin + count, [&](uint32_t a, uint32_t b) {
            const float ca = Axis(m_triLo[a], axis) + Axis(m_triHi[a], axis);
            const float cb = Axis(m_triLo[b], axis) + Axis(m_triHi[b], axis);
            return ca < cb || (ca == cb && a < b);
        });

        // Both children are appended together so the right one is left + 1.
        const uint32_t left = static_cast<uint32_t>(m_nodes.size());
        m_nodes[nodeIndex].first = left;
        m_nodes[nodeIndex].count = 0;
        m_nodes.emplace_back();
        m_nodes.emplace_back();
        BuildRange(left, first, half, depth + 1);
        BuildRange(left + 1, first + half, count - half, depth + 1);
    }

    void TriangleBvh::QueryAabb(const Vec3& lo, const Vec3& hi, std::vector<uint32_t>& outIndices) const
    {
        if (m_nodes.empty()) {
            return;
        }
        uint32_t stack[64];
        uint32_t top = 0;
        stack[top++] = 0;
        while (top > 0) {
            const Node& node = m_nodes[stack[--top]];
            if (!Overlaps(node.lo, node.hi, lo, hi)) {
                continue;
            }
            if (node.count > 0) {
                for (uint32_t i = node.first; i < node.first + node.count; ++i) {
                    const uint32_t t = m_order[i];
                    if (Overlaps(m_triLo[t], m_triHi[t], lo, hi)) {
                        outIndices.push_back(t);
                    }
                }
                continue;
            }
            stack[top++] = node.first;
            stack[top++] = node.first + 1;
        }
    }

    void TriangleBvh::QueryAabbBruteForce(const Vec3& lo, const Vec3& hi, std::vector<uint32_t>& outIndices) const
    {
        for (uint32_t t = 0; t < static_cast<uint32_t>(m_triangles.size()); ++t) {
            if (Overlaps(m_triLo[t], m_triHi[t], lo, hi)) {
                outIndices.push_back(t);
            }
        }
    }

    bool TriangleBvh::RaycastDown(float x, float z, float yTop, float yBottom, float& outY, Vec3& outNormal) const
    {
        std::vector<uint32_t> candidates;
        QueryAabb({ x, yBottom, z }, { x, yTop, z }, candidates);
        bool hit = false;
        for (const uint32_t t : candidates) {
            const CollisionTriangle& tri = m_triangles[t];
            // 2D barycentrics in XZ; the signed area's sign follows the winding, so test both ways.
            const float area = (tri.v1.x - tri.v0.x) * (tri.v2.z - tri.v0.z) - (tri.v2.x - tri.v0.x) * (tri.v1.z - tri.v0.z);
            if (std::abs(area) <= 1e-12f) {
                continue;
            }
            const float w1 = ((x - tri.v0.x) * (tri.v2.z - tri.v0.z) - (tri.v2.x - tri.v0.x) * (z - tri.v0.z)) / area;
            const float w2 = ((tri.v1.x - tri.v0.x) * (z - tri.v0.z) - (x - tri.v0.x) * (tri.v1.z - tri.v0.z)) / area;
            const float w0 = 1.0f - w1 - w2;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                continue;
            }
            const float y = w0 * tri.v0.y + w1 * tri.v1.y + w2 * tri.v2.y;
            if (y > yTop || y < yBottom || (hit && y <= outY)) {
                continue;
            }
            Vec3 normal = Normalize(Cross(tri.v1 - tri.v0, tri.v2 - tri.v0), { 0.0f, 1.0f, 0.0f });
            outNormal = normal.y < 0.0f ? -normal : normal;
            outY = y;
            hit = true;
        }
        return hit;
    }

    bool TriangleBvh::Bounds(Vec3& outLo, Vec3& outHi) const
    {
        if (m_nodes.empty()) {
            return false;
        }
        outLo = m_nodes[0].lo;
        outHi = m_nodes[0].hi;
        return true;
    }

    void TriangleBvh::BuildFromStaticModels(const std::vector<StaticModel*>& models, int modelFilter)
    {
        Clear();
        std::vector<CollisionTriangle> triangles;
        const float identity[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        for (size_t mi = 0; mi < models.size(); ++mi) {
            if (modelFilter >= 0 && static_cast<size_t>(modelFilter) != mi) {
                continue;
            }
            const StaticModel* model = models[mi];
            if (!model || model->GetLoadState() != MeshComponent::MeshLoadState::Ready) {
                ++m_stats.skippedModels;
                continue;
            }
            const MeshComponent& mesh = model->MeshComponentRef();
            const auto& instances = mesh.GetInstanceTransforms();
            const size_t instanceCount = instances.empty() ? 1 : instances.size();
            for (const MeshComponent::StaticMeshSource& source : mesh.GetStaticMeshSources()) {
                if (!source.mesh) {
                    continue;
                }
                if (source.dynamicVertices) {
                    ++m_stats.skippedMeshes;
                    continue;
                }
                const auto& vertices = source.mesh->vertices;
                const auto& indices = source.mesh->indices;
                for (size_t ii = 0; ii < instanceCount; ++ii) {
                    const float* instance = instances.empty() ? identity : instances[ii].data();
                    float localInstance[16];
                    float full[16];
                    Mul4x4(source.localTransform, instance, localInstance);
                    Mul4x4(localInstance, mesh.GetModelMatrix(), full);
                    for (size_t t = 0; t + 2 < indices.size(); t += 3) {
                        const uint32_t i0 = indices[t];
                        const uint32_t i1 = indices[t + 1];
                        const uint32_t i2 = indices[t + 2];
                        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) {
                            continue;
                        }
                        triangles.push_back({ TransformRowVector(full, vertices[i0].position),
                                              TransformRowVector(full, vertices[i1].position),
                                              TransformRowVector(full, vertices[i2].position) });
                    }
                }
            }
        }
        Build(std::move(triangles));
    }
}
