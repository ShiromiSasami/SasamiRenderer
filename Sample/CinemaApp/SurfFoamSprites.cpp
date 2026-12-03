#include "SurfFoamSprites.h"

#include "Common/Jobs/ParallelFor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        // Sprite radius per SurfFoamKind (m). Larger than SurfFoamMesh's octahedra because the falloff leaves
        // the outer part of each sprite nearly transparent. By eye.
        constexpr float kRadius[3] = { 0.065f, 0.11f, 0.05f };
        constexpr float kOpacity[3] = { 1.0f, 0.9f, 0.7f };
        constexpr float kDensityRadius = 0.3f;     // m
        constexpr float kDensityFull = 12.0f;      // neighbours for full clump darkening
        constexpr float kCorners[4][2] = { { -1.0f, -1.0f }, { 1.0f, -1.0f }, { -1.0f, 1.0f }, { 1.0f, 1.0f } };

        constexpr uint32_t kChunk = 512;

        // 4b-3d motion blur of flying drops: the distance a drop travels while the shutter is open. 1/60 s is a
        // 180-degree shutter at the 30 fps the clips are recorded at (film convention; by choice, not measured).
        constexpr float kShutterSeconds = 1.0f / 60.0f;

        // Rock normal of a clinging grain for FoamSprite_VS, in one float (Vertex::color[3], read as TEXCOORD1):
        // octahedral encoding (Cigolle et al. 2014), 11 bits per axis, stored as the integer qx * 2048 + qy
        // (< 2^22, exact in a float). -1 = not clinging.
        float PackRockNormal(const float n[3])
        {
            const float l1 = std::fabs(n[0]) + std::fabs(n[1]) + std::fabs(n[2]);
            float ox = n[0] / (std::max)(l1, 1e-6f);
            float oy = n[2] / (std::max)(l1, 1e-6f);
            if (n[1] < 0.0f)
            {
                const float fx = (1.0f - std::fabs(oy)) * (ox >= 0.0f ? 1.0f : -1.0f);
                const float fy = (1.0f - std::fabs(ox)) * (oy >= 0.0f ? 1.0f : -1.0f);
                ox = fx;
                oy = fy;
            }
            const uint32_t qx = uint32_t(std::lround((ox * 0.5f + 0.5f) * 2047.0f));
            const uint32_t qy = uint32_t(std::lround((oy * 0.5f + 0.5f) * 2047.0f));
            return float(qx * 2048u + qy);
        }

        int64_t CellKey(int64_t x, int64_t y, int64_t z)
        {
            return (x * 73856093) ^ (y * 19349663) ^ (z * 83492791);
        }

        int32_t CellOf(float v)
        {
            return int32_t(std::floor(v / kDensityRadius));
        }

        uint32_t BucketOf(int32_t x, int32_t y, int32_t z, uint32_t mask)
        {
            return (uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u ^ uint32_t(z) * 83492791u) & mask;
        }
    }

    std::vector<float> SurfFoamSprites::ReferenceDensity(const SurfFoamParticles& particles, uint32_t count)
    {
        const std::vector<float>& x = particles.Positions();
        count = (std::min)(count, particles.Count());
        std::unordered_map<int64_t, std::vector<uint32_t>> cells;
        cells.reserve(count);
        auto cellOf = [](float v) { return int64_t(std::floor(v / kDensityRadius)); };
        for (uint32_t p = 0; p < count; ++p)
        {
            cells[CellKey(cellOf(x[p * 3]), cellOf(x[p * 3 + 1]), cellOf(x[p * 3 + 2]))].push_back(p);
        }
        std::vector<float> density(count, 0.0f);
        const float r2 = kDensityRadius * kDensityRadius;
        for (uint32_t p = 0; p < count; ++p)
        {
            const int64_t cx = cellOf(x[p * 3]), cy = cellOf(x[p * 3 + 1]), cz = cellOf(x[p * 3 + 2]);
            uint32_t neighbours = 0;
            for (int64_t dz = -1; dz <= 1; ++dz)
                for (int64_t dy = -1; dy <= 1; ++dy)
                    for (int64_t dx = -1; dx <= 1; ++dx)
                    {
                        const auto it = cells.find(CellKey(cx + dx, cy + dy, cz + dz));
                        if (it == cells.end())
                        {
                            continue;
                        }
                        for (uint32_t q : it->second)
                        {
                            const float ox = x[q * 3] - x[p * 3];
                            const float oy = x[q * 3 + 1] - x[p * 3 + 1];
                            const float oz = x[q * 3 + 2] - x[p * 3 + 2];
                            if (q != p && ox * ox + oy * oy + oz * oz < r2)
                            {
                                ++neighbours;
                            }
                        }
                    }
            density[p] = (std::min)(float(neighbours) / kDensityFull, 1.0f);
        }
        return density;
    }

    void SurfFoamSprites::ComputeDensity(const std::vector<float>& x, uint32_t count)
    {
        // Power-of-two bucket table at least twice the grain count; distinct cells may share a bucket, so a
        // candidate only counts when its own cell is the one being visited (each grain sits in one cell, so
        // it is seen at most once per query).
        uint32_t bucketCount = 64;
        while (bucketCount < count * 2)
        {
            bucketCount <<= 1;
        }
        const uint32_t mask = bucketCount - 1;
        m_cellCoord.resize(size_t(count) * 3);
        m_bucketOf.resize(count);
        m_bucketStart.assign(size_t(bucketCount) + 1, 0);
        m_sorted.resize(count);
        for (uint32_t p = 0; p < count; ++p)
        {
            int32_t* c = &m_cellCoord[size_t(p) * 3];
            c[0] = CellOf(x[size_t(p) * 3]);
            c[1] = CellOf(x[size_t(p) * 3 + 1]);
            c[2] = CellOf(x[size_t(p) * 3 + 2]);
            m_bucketOf[p] = BucketOf(c[0], c[1], c[2], mask);
            ++m_bucketStart[m_bucketOf[p] + 1];
        }
        for (uint32_t b = 0; b < bucketCount; ++b)
        {
            m_bucketStart[b + 1] += m_bucketStart[b];
        }
        {
            std::vector<uint32_t> cursor(m_bucketStart.begin(), m_bucketStart.end() - 1);
            for (uint32_t p = 0; p < count; ++p)
            {
                m_sorted[cursor[m_bucketOf[p]]++] = p;
            }
        }

        m_density.assign(count, 0.0f);
        const float r2 = kDensityRadius * kDensityRadius;
        const uint32_t chunks = (count + kChunk - 1) / kChunk;
        Common::JobSystem::ParallelFor(chunks, [&](uint32_t chunk) {
            const uint32_t end = (std::min)(count, (chunk + 1) * kChunk);
            for (uint32_t p = chunk * kChunk; p < end; ++p)
            {
                const int32_t* c = &m_cellCoord[size_t(p) * 3];
                const float px = x[size_t(p) * 3], py = x[size_t(p) * 3 + 1], pz = x[size_t(p) * 3 + 2];
                uint32_t neighbours = 0;
                for (int32_t dz = -1; dz <= 1; ++dz)
                    for (int32_t dy = -1; dy <= 1; ++dy)
                        for (int32_t dx = -1; dx <= 1; ++dx)
                        {
                            const int32_t qx = c[0] + dx, qy = c[1] + dy, qz = c[2] + dz;
                            const uint32_t b = BucketOf(qx, qy, qz, mask);
                            for (uint32_t i = m_bucketStart[b]; i < m_bucketStart[b + 1]; ++i)
                            {
                                const uint32_t q = m_sorted[i];
                                const int32_t* qc = &m_cellCoord[size_t(q) * 3];
                                if (q == p || qc[0] != qx || qc[1] != qy || qc[2] != qz)
                                {
                                    continue;
                                }
                                const float ox = x[size_t(q) * 3] - px;
                                const float oy = x[size_t(q) * 3 + 1] - py;
                                const float oz = x[size_t(q) * 3 + 2] - pz;
                                if (ox * ox + oy * oy + oz * oz < r2)
                                {
                                    ++neighbours;
                                }
                            }
                        }
                m_density[p] = (std::min)(float(neighbours) / kDensityFull, 1.0f);
            }
        });
    }

    void SurfFoamSprites::Configure(uint32_t capacity)
    {
        m_capacity = capacity;
        m_vertices.assign(size_t(capacity) * 4, Vertex{});
        m_live = 0;
    }

    void SurfFoamSprites::Update(const SurfFoamParticles& particles)
    {
        const auto start = std::chrono::steady_clock::now();
        const uint32_t count = (std::min)(particles.Count(), m_capacity);
        const std::vector<float>& x = particles.Positions();
        const std::vector<uint8_t>& kind = particles.Kinds();
        const std::vector<float>& size = particles.Radii();
        const std::vector<float>& fade = particles.Fade();
        const std::vector<float>& seed = particles.Seeds();
        const std::vector<float>& life = particles.Life();
        const std::vector<float>& lifeSpan = particles.LifeSpan();
        const std::vector<uint8_t>& stuck = particles.Stuck();
        const std::vector<float>& velocity = particles.Velocities();
        const bool fizz = particles.Settings().fizz;

        const auto densityStart = std::chrono::steady_clock::now();
        ComputeDensity(x, count);
        m_lastDensityMs = float(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - densityStart).count());

        for (uint32_t p = 0; p < count; ++p)
        {
            const uint32_t k = (std::min)(uint32_t(kind[p]), 2u);
            const float radius = kRadius[k] * size[p] * (0.4f + 0.6f * fade[p]);
            const float age = std::clamp(1.0f - life[p] / (std::max)(lifeSpan[p], 1e-3f), 0.0f, 1.0f);
            float rockNormal = -1.0f;
            if (stuck[p])
            {
                float n[3];
                RockDistance(particles.Rocks(), &x[size_t(p) * 3], n);
                rockNormal = PackRockNormal(n);
            }
            // Flying drops (fizz only) carry their shutter motion in normal.xy / color.w; the corner comes from
            // SV_VertexID. Stuck grains keep the rock normal in color.w and do not move.
            float motion[3] = { 0.0f, 0.0f, 0.0f };
            if (fizz && !stuck[p] && k == uint32_t(SurfFoamKind::Spray))
            {
                for (int c = 0; c < 3; ++c)
                {
                    motion[c] = velocity[size_t(p) * 3 + c] * kShutterSeconds;
                }
            }
            Vertex* v = &m_vertices[size_t(p) * 4];
            for (int i = 0; i < 4; ++i)
            {
                for (int c = 0; c < 3; ++c)
                {
                    v[i].position[c] = x[size_t(p) * 3 + c];
                }
                v[i].normal[0] = motion[0];
                v[i].normal[1] = motion[1];
                v[i].normal[2] = radius;
                v[i].color[0] = float(k);
                v[i].color[1] = kOpacity[k] * fade[p];
                v[i].color[2] = m_density[p];
                v[i].color[3] = stuck[p] ? rockNormal : motion[2];
                v[i].uv[0] = fizz ? seed[p] : -1.0f;
                v[i].uv[1] = age + (stuck[p] ? 2.0f : 0.0f);   // +2 = clinging to a rock (FoamSprite_VS)
            }
        }
        m_live = count;
        m_lastMs = float(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count());
    }
}
