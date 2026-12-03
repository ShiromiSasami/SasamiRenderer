#pragma once

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer::ParticleCharacter
{
    // Chunked shape matching (particle character stage 4b; Mueller, Heidelberger, Teschner & Gross 2005,
    // "Meshless Deformations Based on Shape Matching"). Capture() freezes a rest shape and splits the
    // particles into clusters by a uniform grid of cell `cellSize` over that shape (each particle in
    // exactly one cluster, all masses 1). Solve() fits, per cluster, the rotation R and centre c that best
    // map the rest offsets q_i onto the current positions (eq. 7: A_pq = sum p_i q_i^T, R = rotational part
    // of A_pq) and writes the goals g_i = R q_i + c. R comes from the iterative extraction of Mueller,
    // Bender, Chentanez & Macklin 2016 ("A Robust Method to Extract the Rotational Part of Deformations"),
    // warm-started from the previous frame's quaternion, because surface samples make nearly planar
    // clusters for which A_pq^T A_pq is singular and the eq. 8 square root fails. Particles of cells with
    // fewer than MIN_CLUSTER_SIZE members stay unclustered: their goal is their own position.
    class ShapeMatchingClusters
    {
    public:
        static constexpr uint32_t MIN_CLUSTER_SIZE = 4;

        // include (count entries, may be null = every particle): only particles with include[i] != 0 join a
        // cluster (stage 5d: just the part a hit broke off); the others stay unclustered.
        void Capture(const float* restPositions, uint32_t count, float cellSize, const uint8_t* include = nullptr);
        void Clear();
        bool IsCaptured() const { return m_count > 0; }

        // positions / outGoals: count * 3 floats. Returns the mean |g - x| over clustered particles.
        float Solve(const float* positions, float* outGoals);

        uint32_t ClusterCount() const { return static_cast<uint32_t>(m_clusterStart.size()) - (m_clusterStart.empty() ? 0u : 1u); }
        uint32_t ClusteredParticles() const { return static_cast<uint32_t>(m_members.size()); }
        float CellSize() const { return m_cellSize; }
        // The clustering as GpuMolecularBodyStream uploads it (stage 2b-3b).
        const std::vector<uint32_t>& ClusterStarts() const { return m_clusterStart; }
        const std::vector<uint32_t>& Members() const { return m_members; }
        const std::vector<float>& RestOffsets() const { return m_restOffset; }

    private:
        uint32_t m_count = 0;
        float m_cellSize = 0.0f;
        std::vector<uint32_t> m_clusterStart;   // ClusterCount() + 1 offsets into m_members
        std::vector<uint32_t> m_members;        // particle indices, grouped by cluster
        std::vector<float> m_restOffset;        // m_members.size() * 3: q_i = x0_i - c0
        std::vector<float> m_rotation;          // ClusterCount() * 4 quaternions (x, y, z, w), warm start
    };

    // Rotational part of the 3x3 matrix a (row-major) by Mueller et al. 2016, Alg. 1: starting from
    // quaternion q (x, y, z, w; updated in place), iterates omega = sum_i r_i x a_i / (|sum_i r_i . a_i| + 1e-9)
    // over the columns r_i of R(q) and a_i of a, and rotates q by omega, at most `iterations` times.
    void ExtractRotation(const float a[9], float q[4], uint32_t iterations);
    // Row-major 3x3 rotation of a unit quaternion (x, y, z, w).
    void QuaternionToMatrix(const float q[4], float r[9]);
}

namespace SasamiEngine { using namespace Renderer; }
