#include "Renderer/ParticleCharacter/SampleElimination.h"

#include "Common/Tools/ScopedPerfTimer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <queue>
#include <unordered_map>
#include <vector>

namespace SasamiEngine::Renderer::ParticleCharacter
{
    namespace
    {
        constexpr double WEIGHT_ALPHA = 8.0;   // Yuksel 2015 sec. 4
        constexpr double LIMIT_BETA = 0.65;    // weight limiting, sec. 5
        constexpr double LIMIT_GAMMA = 1.5;

        // Uniform hash grid over points; Neighbours() visits the 27 cells around a point.
        class PointGrid
        {
        public:
            PointGrid(const std::vector<float>& xyz, float cell) : m_xyz(xyz), m_inv(1.0f / cell)
            {
                const uint32_t n = static_cast<uint32_t>(xyz.size() / 3);
                for (uint32_t i = 0; i < n; ++i) {
                    m_cells[Key(Cell(&xyz[i * 3]))].push_back(i);
                }
            }

            template <typename Fn>
            void Neighbours(const float* p, Fn&& fn) const
            {
                const auto c = Cell(p);
                for (int dz = -1; dz <= 1; ++dz) {
                    for (int dy = -1; dy <= 1; ++dy) {
                        for (int dx = -1; dx <= 1; ++dx) {
                            const auto it = m_cells.find(Key({ c[0] + dx, c[1] + dy, c[2] + dz }));
                            if (it == m_cells.end()) {
                                continue;
                            }
                            for (uint32_t j : it->second) {
                                fn(j);
                            }
                        }
                    }
                }
            }

        private:
            struct Int3 { int v[3]; int operator[](int i) const { return v[i]; } };

            Int3 Cell(const float* p) const
            {
                return { { static_cast<int>(std::floor(p[0] * m_inv)), static_cast<int>(std::floor(p[1] * m_inv)),
                           static_cast<int>(std::floor(p[2] * m_inv)) } };
            }

            static uint64_t Key(const Int3& c)
            {
                return (static_cast<uint64_t>(static_cast<uint32_t>(c[0]) & 0x1FFFFFu) << 42)
                     | (static_cast<uint64_t>(static_cast<uint32_t>(c[1]) & 0x1FFFFFu) << 21)
                     | (static_cast<uint64_t>(static_cast<uint32_t>(c[2]) & 0x1FFFFFu));
            }

            const std::vector<float>& m_xyz;
            float m_inv;
            std::unordered_map<uint64_t, std::vector<uint32_t>> m_cells;
        };

        std::vector<float> BindPositions(const SurfaceSampleSet& set, const float* positions)
        {
            std::vector<float> xyz(set.samples.size() * 3);
            InterpolateSamples(set, positions, nullptr, 3, xyz.data(), nullptr);
            return xyz;
        }

        float Distance(const float* a, const float* b)
        {
            const float dx = a[0] - b[0];
            const float dy = a[1] - b[1];
            const float dz = a[2] - b[2];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }
    }

    bool EliminateSamples(const SurfaceSampleSet& candidates, const float* positions, uint32_t targetCount,
                          SurfaceSampleSet& out, SampleEliminationStats& stats, std::string& error)
    {
        const auto start = std::chrono::steady_clock::now();
        stats = SampleEliminationStats{};
        const uint32_t m = static_cast<uint32_t>(candidates.samples.size());
        if (targetCount == 0 || targetCount >= m) {
            error = "target count must be in [1, candidates)";
            return false;
        }
        if (!(candidates.totalArea > 0.0)) {
            error = "candidate set has no area";
            return false;
        }

        const std::vector<float> xyz = BindPositions(candidates, positions);
        const double radiusMax = std::sqrt(candidates.totalArea / (2.0 * std::sqrt(3.0) * targetCount));
        const double dMax = 2.0 * radiusMax;
        const double dMin = dMax * (1.0 - std::pow(static_cast<double>(targetCount) / m, LIMIT_GAMMA)) * LIMIT_BETA;

        // Neighbour lists with their pair weights (symmetric, so removing i subtracts w_ij from each j).
        std::vector<uint32_t> offsets(m + 1, 0);
        std::vector<uint32_t> neighbours;
        std::vector<double> pairWeights;
        std::vector<double> weight(m, 0.0);
        {
            const PointGrid grid(xyz, static_cast<float>(dMax));
            for (uint32_t i = 0; i < m; ++i) {
                offsets[i] = static_cast<uint32_t>(neighbours.size());
                grid.Neighbours(&xyz[i * 3], [&](uint32_t j) {
                    if (j == i) {
                        return;
                    }
                    double d = Distance(&xyz[i * 3], &xyz[j * 3]);
                    if (d >= dMax) {
                        return;
                    }
                    d = (std::max)(d, dMin);
                    const double w = std::pow(1.0 - d / dMax, WEIGHT_ALPHA);
                    neighbours.push_back(j);
                    pairWeights.push_back(w);
                    weight[i] += w;
                });
            }
            offsets[m] = static_cast<uint32_t>(neighbours.size());
        }

        // Max-heap with lazy updates: an entry is live while it matches the candidate's current weight.
        struct Entry
        {
            double w;
            uint32_t i;
            bool operator<(const Entry& o) const { return w < o.w || (w == o.w && i > o.i); }
        };
        std::priority_queue<Entry> heap;
        for (uint32_t i = 0; i < m; ++i) {
            heap.push({ weight[i], i });
        }
        std::vector<uint8_t> removed(m, 0);
        uint32_t remaining = m;
        while (remaining > targetCount && !heap.empty()) {
            const Entry top = heap.top();
            heap.pop();
            if (removed[top.i] || top.w != weight[top.i]) {
                continue;
            }
            removed[top.i] = 1;
            --remaining;
            for (uint32_t k = offsets[top.i]; k < offsets[top.i + 1]; ++k) {
                const uint32_t j = neighbours[k];
                if (removed[j]) {
                    continue;
                }
                weight[j] -= pairWeights[k];
                heap.push({ weight[j], j });
            }
        }

        out = candidates;
        out.samples.clear();
        out.samples.reserve(targetCount);
        for (uint32_t i = 0; i < m; ++i) {
            if (!removed[i]) {
                out.samples.push_back(candidates.samples[i]);
            }
        }
        stats.candidates = m;
        stats.kept = static_cast<uint32_t>(out.samples.size());
        stats.radiusMax = static_cast<float>(radiusMax);
        stats.eliminateMs = Common::Performance::MillisecondsSince(start);
        return true;
    }

    void NearestNeighbourStats(const SurfaceSampleSet& set, const float* positions, float cell,
                               float& outMean, float& outMin)
    {
        const std::vector<float> xyz = BindPositions(set, positions);
        const uint32_t n = static_cast<uint32_t>(set.samples.size());
        const PointGrid grid(xyz, cell);
        double sum = 0.0;
        uint32_t counted = 0;
        float minimum = 1e30f;
        for (uint32_t i = 0; i < n; ++i) {
            float nearest = 1e30f;
            grid.Neighbours(&xyz[i * 3], [&](uint32_t j) {
                if (j != i) {
                    nearest = (std::min)(nearest, Distance(&xyz[i * 3], &xyz[j * 3]));
                }
            });
            if (nearest < 1e30f) {
                sum += nearest;
                ++counted;
                minimum = (std::min)(minimum, nearest);
            }
        }
        outMean = counted ? static_cast<float>(sum / counted) : 0.0f;
        outMin = counted ? minimum : 0.0f;
    }
}
