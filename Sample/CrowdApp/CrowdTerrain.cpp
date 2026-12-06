#include "CrowdTerrain.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::Sample::Crowd
{
    namespace
    {
        float LatticeValue(int32_t i, int32_t j, uint32_t seed)
        {
            uint32_t x = static_cast<uint32_t>(i) * 73856093u ^ static_cast<uint32_t>(j) * 19349663u ^ seed * 83492791u;
            x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
            return static_cast<float>(x & 0xFFFFFFu) / 16777215.0f;
        }

        // Value noise with smoothstep weights, in [0, 1].
        float ValueNoise(float x, float z, uint32_t seed)
        {
            const float fx0 = std::floor(x), fz0 = std::floor(z);
            const int32_t ix = static_cast<int32_t>(fx0), iz = static_cast<int32_t>(fz0);
            float tx = x - fx0, tz = z - fz0;
            tx = tx * tx * (3.0f - 2.0f * tx);
            tz = tz * tz * (3.0f - 2.0f * tz);
            const float a = LatticeValue(ix, iz, seed), b = LatticeValue(ix + 1, iz, seed);
            const float c = LatticeValue(ix, iz + 1, seed), d = LatticeValue(ix + 1, iz + 1, seed);
            const float bottom = a + (b - a) * tx, top = c + (d - c) * tx;
            return bottom + (top - bottom) * tz;
        }
    }

    void CrowdTerrain::Generate(uint32_t resolution, float size, float amplitude, uint32_t seed)
    {
        m_resolution = (std::max)(resolution, 2u);
        m_cellSize = size / static_cast<float>(m_resolution - 1);
        m_minX = -0.5f * size;
        m_minZ = -0.5f * size;
        m_heights.assign(static_cast<size_t>(m_resolution) * m_resolution, 0.0f);

        // Four octaves, the widest 90 m across, so the crowd square (tens of metres) sits on a
        // few gentle hills rather than on noise.
        constexpr float kBaseWavelength = 90.0f;
        constexpr int kOctaves = 4;
        for (uint32_t z = 0; z < m_resolution; ++z) {
            for (uint32_t x = 0; x < m_resolution; ++x) {
                const float wx = m_minX + m_cellSize * static_cast<float>(x);
                const float wz = m_minZ + m_cellSize * static_cast<float>(z);
                float sum = 0.0f, weight = 0.0f, amp = 1.0f, freq = 1.0f / kBaseWavelength;
                for (int o = 0; o < kOctaves; ++o) {
                    sum += amp * ValueNoise(wx * freq, wz * freq, seed + static_cast<uint32_t>(o));
                    weight += amp;
                    amp *= 0.45f;
                    freq *= 2.0f;
                }
                m_heights[static_cast<size_t>(z) * m_resolution + x] = amplitude * sum / weight;
            }
        }

        const float centre = HeightAt(0.0f, 0.0f);
        for (float& h : m_heights) {
            h -= centre;
        }
        const auto [lo, hi] = std::minmax_element(m_heights.begin(), m_heights.end());
        m_minHeight = *lo;
        m_maxHeight = *hi;
    }

    bool CrowdTerrain::Contains(float x, float z) const
    {
        const float size = Size();
        return m_resolution >= 2 && x >= m_minX && z >= m_minZ && x <= m_minX + size && z <= m_minZ + size;
    }

    void CrowdTerrain::Locate(float x, float z, uint32_t& cx, uint32_t& cz, float& fx, float& fz) const
    {
        const float last = static_cast<float>(m_resolution - 1);
        const float gx = std::clamp((x - m_minX) / m_cellSize, 0.0f, last);
        const float gz = std::clamp((z - m_minZ) / m_cellSize, 0.0f, last);
        cx = (std::min)(static_cast<uint32_t>(gx), m_resolution - 2);
        cz = (std::min)(static_cast<uint32_t>(gz), m_resolution - 2);
        fx = gx - static_cast<float>(cx);
        fz = gz - static_cast<float>(cz);
    }

    float CrowdTerrain::HeightAt(float x, float z) const
    {
        if (m_resolution < 2) {
            return 0.0f;
        }
        uint32_t cx, cz;
        float fx, fz;
        Locate(x, z, cx, cz, fx, fz);
        const float h00 = At(cx, cz), h10 = At(cx + 1, cz), h01 = At(cx, cz + 1), h11 = At(cx + 1, cz + 1);
        if (fx + fz <= 1.0f) {
            return h00 + (h10 - h00) * fx + (h01 - h00) * fz;
        }
        return h11 + (h01 - h11) * (1.0f - fx) + (h10 - h11) * (1.0f - fz);
    }

    void CrowdTerrain::NormalAt(float x, float z, float outNormal[3]) const
    {
        float dx = 0.0f, dz = 0.0f;
        if (m_resolution >= 2) {
            uint32_t cx, cz;
            float fx, fz;
            Locate(x, z, cx, cz, fx, fz);
            const float h00 = At(cx, cz), h10 = At(cx + 1, cz), h01 = At(cx, cz + 1), h11 = At(cx + 1, cz + 1);
            dx = (fx + fz <= 1.0f) ? (h10 - h00) : (h11 - h01);
            dz = (fx + fz <= 1.0f) ? (h01 - h00) : (h11 - h10);
            dx /= m_cellSize;
            dz /= m_cellSize;
        }
        const float inv = 1.0f / std::sqrt(dx * dx + 1.0f + dz * dz);
        outNormal[0] = -dx * inv;
        outNormal[1] = inv;
        outNormal[2] = -dz * inv;
    }

    Mesh CrowdTerrain::BuildMesh() const
    {
        Mesh mesh;
        mesh.vertices.clear();
        mesh.indices.clear();
        if (m_resolution < 2) {
            return mesh;
        }
        const uint32_t n = m_resolution;
        mesh.vertices.resize(static_cast<size_t>(n) * n);
        for (uint32_t z = 0; z < n; ++z) {
            for (uint32_t x = 0; x < n; ++x) {
                // Smooth shading normal from central differences (one-sided at the border).
                const uint32_t xl = x > 0 ? x - 1 : x, xr = x + 1 < n ? x + 1 : x;
                const uint32_t zl = z > 0 ? z - 1 : z, zr = z + 1 < n ? z + 1 : z;
                const float dx = (At(xr, z) - At(xl, z)) / (m_cellSize * static_cast<float>(xr - xl));
                const float dz = (At(x, zr) - At(x, zl)) / (m_cellSize * static_cast<float>(zr - zl));
                const float inv = 1.0f / std::sqrt(dx * dx + 1.0f + dz * dz);

                Vertex& v = mesh.vertices[static_cast<size_t>(z) * n + x];
                v.position[0] = m_minX + m_cellSize * static_cast<float>(x);
                v.position[1] = At(x, z);
                v.position[2] = m_minZ + m_cellSize * static_cast<float>(z);
                v.normal[0] = -dx * inv;
                v.normal[1] = inv;
                v.normal[2] = -dz * inv;
                v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
                v.uv[0] = static_cast<float>(x) / static_cast<float>(n - 1);
                v.uv[1] = static_cast<float>(z) / static_cast<float>(n - 1);
            }
        }
        // Same winding and diagonal as WaveApp's FlipHeightFieldMesh (clockwise seen from above).
        mesh.indices.reserve(static_cast<size_t>(n - 1) * (n - 1) * 6);
        for (uint32_t z = 0; z + 1 < n; ++z) {
            for (uint32_t x = 0; x + 1 < n; ++x) {
                const uint32_t i0 = z * n + x;
                const uint32_t i1 = i0 + 1;
                const uint32_t i2 = i0 + n;
                const uint32_t i3 = i2 + 1;
                mesh.indices.insert(mesh.indices.end(), { i0, i2, i1, i1, i2, i3 });
            }
        }
        return mesh;
    }
}
