#include "Renderer/ParticleCharacter/ShapeMatchingClusters.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace SasamiEngine::inline Renderer::ParticleCharacter
{
    namespace
    {
        constexpr uint32_t EXTRACT_ITERATIONS = 10;

        uint64_t CellKey(const float* p, float invCell)
        {
            auto axis = [&](float v) {
                return static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int>(std::floor(v * invCell))) & 0x1FFFFFu);
            };
            return (axis(p[0]) << 42) | (axis(p[1]) << 21) | axis(p[2]);
        }

        void NormalizeQuaternion(float q[4])
        {
            const float len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
            if (len > 0.0f) {
                for (int k = 0; k < 4; ++k) q[k] /= len;
            } else {
                q[0] = q[1] = q[2] = 0.0f;
                q[3] = 1.0f;
            }
        }
    }

    void QuaternionToMatrix(const float q[4], float r[9])
    {
        const float x = q[0], y = q[1], z = q[2], w = q[3];
        r[0] = 1.0f - 2.0f * (y * y + z * z); r[1] = 2.0f * (x * y - w * z);        r[2] = 2.0f * (x * z + w * y);
        r[3] = 2.0f * (x * y + w * z);        r[4] = 1.0f - 2.0f * (x * x + z * z); r[5] = 2.0f * (y * z - w * x);
        r[6] = 2.0f * (x * z - w * y);        r[7] = 2.0f * (y * z + w * x);        r[8] = 1.0f - 2.0f * (x * x + y * y);
    }

    void ExtractRotation(const float a[9], float q[4], uint32_t iterations)
    {
        for (uint32_t it = 0; it < iterations; ++it) {
            float r[9];
            QuaternionToMatrix(q, r);
            // Columns: r_i = (r[i], r[3 + i], r[6 + i]), a_i likewise.
            float omega[3] = { 0.0f, 0.0f, 0.0f };
            float dotSum = 0.0f;
            for (int i = 0; i < 3; ++i) {
                const float rc[3] = { r[i], r[3 + i], r[6 + i] };
                const float ac[3] = { a[i], a[3 + i], a[6 + i] };
                omega[0] += rc[1] * ac[2] - rc[2] * ac[1];
                omega[1] += rc[2] * ac[0] - rc[0] * ac[2];
                omega[2] += rc[0] * ac[1] - rc[1] * ac[0];
                dotSum += rc[0] * ac[0] + rc[1] * ac[1] + rc[2] * ac[2];
            }
            const float scale = 1.0f / (std::fabs(dotSum) + 1.0e-9f);
            for (float& o : omega) o *= scale;
            const float angle = std::sqrt(omega[0] * omega[0] + omega[1] * omega[1] + omega[2] * omega[2]);
            if (angle < 1.0e-9f) {
                break;
            }
            const float s = std::sin(0.5f * angle) / angle;
            const float d[4] = { omega[0] * s, omega[1] * s, omega[2] * s, std::cos(0.5f * angle) };
            // q = d * q (world-space increment)
            const float n[4] = {
                d[3] * q[0] + d[0] * q[3] + d[1] * q[2] - d[2] * q[1],
                d[3] * q[1] - d[0] * q[2] + d[1] * q[3] + d[2] * q[0],
                d[3] * q[2] + d[0] * q[1] - d[1] * q[0] + d[2] * q[3],
                d[3] * q[3] - d[0] * q[0] - d[1] * q[1] - d[2] * q[2],
            };
            for (int k = 0; k < 4; ++k) q[k] = n[k];
            NormalizeQuaternion(q);
        }
    }

    void ShapeMatchingClusters::Clear()
    {
        m_count = 0;
        m_clusterStart.clear();
        m_members.clear();
        m_restOffset.clear();
        m_rotation.clear();
    }

    void ShapeMatchingClusters::Capture(const float* restPositions, uint32_t count, float cellSize, const uint8_t* include)
    {
        Clear();
        if (count == 0 || !(cellSize > 0.0f)) {
            return;
        }
        m_count = count;
        m_cellSize = cellSize;
        const float invCell = 1.0f / cellSize;

        // Cells in first-touch order so the cluster order is deterministic.
        std::unordered_map<uint64_t, uint32_t> cellIndex;
        std::vector<std::vector<uint32_t>> cells;
        for (uint32_t i = 0; i < count; ++i) {
            if (include != nullptr && include[i] == 0) {
                continue;
            }
            const auto [it, inserted] = cellIndex.emplace(CellKey(&restPositions[i * 3], invCell),
                                                          static_cast<uint32_t>(cells.size()));
            if (inserted) {
                cells.emplace_back();
            }
            cells[it->second].push_back(i);
        }

        m_clusterStart.push_back(0);
        for (const std::vector<uint32_t>& cell : cells) {
            if (cell.size() < MIN_CLUSTER_SIZE) {
                continue;
            }
            double c[3] = { 0.0, 0.0, 0.0 };
            for (uint32_t i : cell) {
                for (int a = 0; a < 3; ++a) c[a] += restPositions[i * 3 + a];
            }
            for (double& v : c) v /= static_cast<double>(cell.size());
            for (uint32_t i : cell) {
                m_members.push_back(i);
                for (int a = 0; a < 3; ++a) {
                    m_restOffset.push_back(restPositions[i * 3 + a] - static_cast<float>(c[a]));
                }
            }
            m_clusterStart.push_back(static_cast<uint32_t>(m_members.size()));
            m_rotation.insert(m_rotation.end(), { 0.0f, 0.0f, 0.0f, 1.0f });
        }
    }

    float ShapeMatchingClusters::Solve(const float* positions, float* outGoals)
    {
        std::copy(positions, positions + static_cast<size_t>(m_count) * 3, outGoals);
        const uint32_t clusters = ClusterCount();
        double errorSum = 0.0;
        for (uint32_t k = 0; k < clusters; ++k) {
            const uint32_t begin = m_clusterStart[k];
            const uint32_t end = m_clusterStart[k + 1];
            const float inv = 1.0f / static_cast<float>(end - begin);

            float c[3] = { 0.0f, 0.0f, 0.0f };
            for (uint32_t m = begin; m < end; ++m) {
                for (int a = 0; a < 3; ++a) c[a] += positions[m_members[m] * 3 + a];
            }
            for (float& v : c) v *= inv;

            // A_pq = sum (x_i - c) q_i^T, row-major.
            float apq[9] = {};
            for (uint32_t m = begin; m < end; ++m) {
                const float* x = &positions[m_members[m] * 3];
                const float* q = &m_restOffset[static_cast<size_t>(m) * 3];
                for (int r = 0; r < 3; ++r) {
                    const float p = x[r] - c[r];
                    for (int col = 0; col < 3; ++col) apq[r * 3 + col] += p * q[col];
                }
            }

            float* quat = &m_rotation[static_cast<size_t>(k) * 4];
            ExtractRotation(apq, quat, EXTRACT_ITERATIONS);
            float rot[9];
            QuaternionToMatrix(quat, rot);

            for (uint32_t m = begin; m < end; ++m) {
                const uint32_t i = m_members[m];
                const float* q = &m_restOffset[static_cast<size_t>(m) * 3];
                float d2 = 0.0f;
                for (int r = 0; r < 3; ++r) {
                    const float g = rot[r * 3 + 0] * q[0] + rot[r * 3 + 1] * q[1] + rot[r * 3 + 2] * q[2] + c[r];
                    outGoals[i * 3 + r] = g;
                    const float e = g - positions[i * 3 + r];
                    d2 += e * e;
                }
                errorSum += std::sqrt(d2);
            }
        }
        return m_members.empty() ? 0.0f : static_cast<float>(errorSum / static_cast<double>(m_members.size()));
    }
}
