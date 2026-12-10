#include "Renderer/Voxel/WindFireReach.h"

#include "Renderer/Voxel/WindEmitterSet.h"
#include "Renderer/Voxel/WindFireSpread.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Renderer::Voxel
{
    namespace
    {
        constexpr float MIN_HORIZONTAL = 1e-4f;
        constexpr float SECTOR_COS = 0.5f;      // 60 deg

        // Nearest rank on a sorted list.
        float Percentile(const std::vector<float>& sorted, float q)
        {
            const size_t n = sorted.size();
            const size_t rank = static_cast<size_t>(std::ceil(q * static_cast<float>(n)));
            return sorted[(std::min)(rank > 0 ? rank - 1 : 0, n - 1)];
        }
    }

    std::vector<FireReachStats> MeasureFireReach(const WindFireSpread& fire, const WindEmitterSet& sources,
                                                 const float referenceWind[3], const IWindVelocityField& wind)
    {
        std::vector<FireReachStats> stats(sources.Count());
        if (stats.empty() || !fire.IsBuilt()) {
            return stats;
        }
        float along[2] = { 1.0f, 0.0f };   // xz
        const float refLen = std::sqrt(referenceWind[0] * referenceWind[0] + referenceWind[2] * referenceWind[2]);
        if (refLen > MIN_HORIZONTAL) {
            along[0] = referenceWind[0] / refLen;
            along[1] = referenceWind[2] / refLen;
        }
        const float across[2] = { -along[1], along[0] };
        const float nearSource = 0.5f * fire.Desc().voxelSize;

        std::vector<std::vector<float>> speeds(stats.size());
        std::vector<double> cosSum(stats.size(), 0.0);
        std::vector<uint32_t> cosCount(stats.size(), 0);
        for (const std::vector<uint32_t>* cells : { &fire.BurntCells(), &fire.BurningCells() }) {
            for (const uint32_t cell : *cells) {
                float q[3];
                fire.SurfacePoint(cell, q);
                uint32_t best = 0;
                float bestDist = 0.0f;
                for (uint32_t i = 0; i < sources.Count(); ++i) {
                    const float* p = sources.Position(i);
                    const float dx = q[0] - p[0];
                    const float dy = q[1] - p[1];
                    const float dz = q[2] - p[2];
                    const float d = dx * dx + dy * dy + dz * dz;
                    if (i == 0 || d < bestDist) {
                        best = i;
                        bestDist = d;
                    }
                }
                const float* p = sources.Position(best);
                FireReachStats& out = stats[best];
                ++out.cells;
                const float ox = q[0] - p[0];
                const float oy = q[1] - p[1];
                const float oz = q[2] - p[2];
                const float a = ox * along[0] + oz * along[1];
                const float c = ox * across[0] + oz * across[1];
                out.downwind = (std::max)(out.downwind, a);
                out.upwind = (std::max)(out.upwind, -a);
                out.side = (std::max)(out.side, std::abs(c));
                out.rise = (std::max)(out.rise, oy);
                out.drop = (std::max)(out.drop, -oy);
                const float h = std::sqrt(ox * ox + oz * oz);
                if (h > nearSource) {
                    const float cosOffset = a / h;
                    if (cosOffset >= SECTOR_COS) {
                        ++out.downCells;
                    } else if (cosOffset <= -SECTOR_COS) {
                        ++out.upCells;
                    } else {
                        ++out.sideCells;
                    }
                }

                float s[3];
                fire.WindSamplePoint(cell, s);
                if (!wind.Contains(s)) {
                    continue;
                }
                float u[3];
                wind.Velocity(s, u);
                const float speed = std::sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
                speeds[best].push_back(speed);
                if (speed < FIRE_REACH_CALM_SPEED) {
                    ++out.calmCells;
                    continue;
                }
                const float uh = std::sqrt(u[0] * u[0] + u[2] * u[2]);
                if (uh > MIN_HORIZONTAL) {
                    const float cosLocal = (u[0] * along[0] + u[2] * along[1]) / uh;
                    cosSum[best] += cosLocal;
                    ++cosCount[best];
                    if (cosLocal < 0.0f) {
                        ++out.againstCells;
                    }
                }
            }
        }
        for (size_t i = 0; i < stats.size(); ++i) {
            FireReachStats& out = stats[i];
            std::vector<float>& list = speeds[i];
            out.sampled = static_cast<uint32_t>(list.size());
            if (!list.empty()) {
                std::sort(list.begin(), list.end());
                double sum = 0.0;
                for (const float v : list) {
                    sum += v;
                }
                out.speedMean = static_cast<float>(sum / static_cast<double>(list.size()));
                out.speedMin = list.front();
                out.speedMax = list.back();
                out.speedP10 = Percentile(list, 0.1f);
                out.speedP50 = Percentile(list, 0.5f);
                out.speedP90 = Percentile(list, 0.9f);
            }
            if (cosCount[i] > 0) {
                out.meanLocalCos = static_cast<float>(cosSum[i] / static_cast<double>(cosCount[i]));
            }
        }
        return stats;
    }
}
