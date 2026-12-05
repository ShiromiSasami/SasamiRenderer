#pragma once
#include "Renderer/Animation/AnimMath.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Application
{
    class StaticModel;
}

// World-space triangle soup with a CPU bounding volume hierarchy for overlap queries (character
// collision). Built once from the static models; it does not follow later edits or moves.
// Median split on the longest centroid axis, leaves of <= 4 triangles (no SAH).
namespace SasamiEngine::Application::Gameplay
{
    using Renderer::Anim::Vec3;

    struct CollisionTriangle
    {
        Vec3 v0;
        Vec3 v1;
        Vec3 v2;
    };

    struct TriangleBvhStats
    {
        uint32_t triangles = 0;
        uint32_t nodes = 0;
        uint32_t depth = 0;
        uint32_t skippedModels = 0;   // models not Ready (loading/empty)
        uint32_t skippedMeshes = 0;   // dynamicVertices meshes (their CPU copy is not what is drawn)
        uint32_t degenerate = 0;      // zero-area triangles dropped
    };

    class TriangleBvh
    {
    public:
        void Clear();
        void Build(std::vector<CollisionTriangle> triangles);
        // Takes every Ready static model (mesh local transform x instance x model matrix, as
        // MeshComponent::IntersectRay). modelFilter < 0 = all, else only that index of models.
        void BuildFromStaticModels(const std::vector<StaticModel*>& models, int modelFilter = -1);

        // Appends the indices of every triangle whose bounds overlap [lo, hi].
        void QueryAabb(const Vec3& lo, const Vec3& hi, std::vector<uint32_t>& outIndices) const;
        // Same answer by a linear scan (selftest reference).
        void QueryAabbBruteForce(const Vec3& lo, const Vec3& hi, std::vector<uint32_t>& outIndices) const;
        // Vertical ray from (x, yTop, z) down to yBottom: the highest triangle crossing it. Edges
        // count as inside, vertical triangles never hit. outNormal is unit and faces up (y >= 0).
        bool RaycastDown(float x, float z, float yTop, float yBottom, float& outY, Vec3& outNormal) const;

        const std::vector<CollisionTriangle>& Triangles() const { return m_triangles; }
        const TriangleBvhStats& Stats() const { return m_stats; }
        bool Empty() const { return m_triangles.empty(); }
        bool Bounds(Vec3& outLo, Vec3& outHi) const;

    private:
        struct Node
        {
            Vec3 lo;
            Vec3 hi;
            uint32_t first = 0;     // leaf: first index into m_order; inner: left child (right = left + 1)
            uint32_t count = 0;     // > 0 = leaf
        };

        void BuildRange(uint32_t nodeIndex, uint32_t first, uint32_t count, uint32_t depth);

        std::vector<CollisionTriangle> m_triangles;
        std::vector<Vec3> m_triLo;
        std::vector<Vec3> m_triHi;
        std::vector<uint32_t> m_order;
        std::vector<Node> m_nodes;
        TriangleBvhStats m_stats;
    };
}

namespace SasamiEngine { using namespace Application; }
