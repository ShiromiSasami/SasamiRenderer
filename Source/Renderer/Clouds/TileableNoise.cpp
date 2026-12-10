#include "Renderer/Clouds/TileableNoise.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Renderer::Clouds
{
    namespace
    {
        // pcg3d (Jarzynski & Olano 2020), the same hash the volume noise shader uses.
        void Pcg3(uint32_t& x, uint32_t& y, uint32_t& z)
        {
            x = x * 1664525u + 1013904223u;
            y = y * 1664525u + 1013904223u;
            z = z * 1664525u + 1013904223u;
            x += y * z;
            y += z * x;
            z += x * y;
            x ^= x >> 16u;
            y ^= y >> 16u;
            z ^= z >> 16u;
            x += y * z;
            y += z * x;
            z += x * y;
        }

        float ToUnit(uint32_t v)
        {
            return static_cast<float>(v >> 8) * (1.0f / 16777216.0f);
        }

        uint32_t Wrap(int32_t i, uint32_t period)
        {
            const int32_t p = static_cast<int32_t>(period);
            const int32_t m = i % p;
            return static_cast<uint32_t>(m < 0 ? m + p : m);
        }

        float Fade(float t)
        {
            return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
        }

        float Lerp(float a, float b, float t)
        {
            return a + (b - a) * t;
        }

        // Gradient at a wrapped lattice point: one of the 12 cube-edge directions (Perlin 2002).
        float Grad3(uint32_t ix, uint32_t iy, uint32_t iz, uint32_t seed, float dx, float dy, float dz)
        {
            uint32_t a = ix, b = iy, c = iz ^ (seed * 0x9E3779B9u);
            Pcg3(a, b, c);
            switch (a % 12u) {
            case 0:  return  dx + dy;
            case 1:  return -dx + dy;
            case 2:  return  dx - dy;
            case 3:  return -dx - dy;
            case 4:  return  dx + dz;
            case 5:  return -dx + dz;
            case 6:  return  dx - dz;
            case 7:  return -dx - dz;
            case 8:  return  dy + dz;
            case 9:  return -dy + dz;
            case 10: return  dy - dz;
            default: return -dy - dz;
            }
        }

        float Grad2(uint32_t ix, uint32_t iy, uint32_t seed, float dx, float dy)
        {
            uint32_t a = ix, b = iy, c = seed * 0x9E3779B9u + 0x85EBCA6Bu;
            Pcg3(a, b, c);
            const float angle = ToUnit(a) * 6.28318530718f;
            return std::cos(angle) * dx + std::sin(angle) * dy;
        }

        void FeaturePoint3(uint32_t ix, uint32_t iy, uint32_t iz, uint32_t seed, float out[3])
        {
            uint32_t a = ix, b = iy, c = iz + seed * 0x27D4EB2Fu;
            Pcg3(a, b, c);
            out[0] = ToUnit(a);
            out[1] = ToUnit(b);
            out[2] = ToUnit(c);
        }
    }

    float PeriodicPerlin3(float x, float y, float z, uint32_t period, uint32_t seed)
    {
        const float px = x * static_cast<float>(period);
        const float py = y * static_cast<float>(period);
        const float pz = z * static_cast<float>(period);
        const int32_t ix = static_cast<int32_t>(std::floor(px));
        const int32_t iy = static_cast<int32_t>(std::floor(py));
        const int32_t iz = static_cast<int32_t>(std::floor(pz));
        const float fx = px - static_cast<float>(ix);
        const float fy = py - static_cast<float>(iy);
        const float fz = pz - static_cast<float>(iz);

        float corner[8];
        for (uint32_t c = 0; c < 8; ++c) {
            const int32_t ox = static_cast<int32_t>(c & 1u);
            const int32_t oy = static_cast<int32_t>((c >> 1) & 1u);
            const int32_t oz = static_cast<int32_t>((c >> 2) & 1u);
            corner[c] = Grad3(Wrap(ix + ox, period), Wrap(iy + oy, period), Wrap(iz + oz, period), seed,
                              fx - static_cast<float>(ox), fy - static_cast<float>(oy), fz - static_cast<float>(oz));
        }
        const float u = Fade(fx), v = Fade(fy), w = Fade(fz);
        const float x00 = Lerp(corner[0], corner[1], u);
        const float x10 = Lerp(corner[2], corner[3], u);
        const float x01 = Lerp(corner[4], corner[5], u);
        const float x11 = Lerp(corner[6], corner[7], u);
        const float n = Lerp(Lerp(x00, x10, v), Lerp(x01, x11, v), w);
        // Improved Perlin noise lies within about [-1, 1] with these gradients.
        return std::clamp(n * 0.5f + 0.5f, 0.0f, 1.0f);
    }

    float PeriodicPerlinFbm3(float x, float y, float z, uint32_t basePeriod, uint32_t octaves, uint32_t seed)
    {
        float sum = 0.0f, amplitude = 1.0f, norm = 0.0f;
        uint32_t period = basePeriod;
        for (uint32_t o = 0; o < octaves; ++o) {
            sum += amplitude * PeriodicPerlin3(x, y, z, period, seed + o * 101u);
            norm += amplitude;
            amplitude *= 0.5f;
            period *= 2u;
        }
        return sum / norm;
    }

    float PeriodicWorley3(float x, float y, float z, uint32_t cells, uint32_t seed)
    {
        const float px = x * static_cast<float>(cells);
        const float py = y * static_cast<float>(cells);
        const float pz = z * static_cast<float>(cells);
        const int32_t ix = static_cast<int32_t>(std::floor(px));
        const int32_t iy = static_cast<int32_t>(std::floor(py));
        const int32_t iz = static_cast<int32_t>(std::floor(pz));
        float best = 1e9f;
        for (int32_t dz = -1; dz <= 1; ++dz) {
            for (int32_t dy = -1; dy <= 1; ++dy) {
                for (int32_t dx = -1; dx <= 1; ++dx) {
                    float fp[3];
                    FeaturePoint3(Wrap(ix + dx, cells), Wrap(iy + dy, cells), Wrap(iz + dz, cells), seed, fp);
                    const float ex = static_cast<float>(ix + dx) + fp[0] - px;
                    const float ey = static_cast<float>(iy + dy) + fp[1] - py;
                    const float ez = static_cast<float>(iz + dz) + fp[2] - pz;
                    best = std::min(best, ex * ex + ey * ey + ez * ez);
                }
            }
        }
        return std::min(std::sqrt(best), 1.0f);
    }

    float PeriodicPerlin2(float x, float y, uint32_t period, uint32_t seed)
    {
        const float px = x * static_cast<float>(period);
        const float py = y * static_cast<float>(period);
        const int32_t ix = static_cast<int32_t>(std::floor(px));
        const int32_t iy = static_cast<int32_t>(std::floor(py));
        const float fx = px - static_cast<float>(ix);
        const float fy = py - static_cast<float>(iy);
        const float g00 = Grad2(Wrap(ix, period), Wrap(iy, period), seed, fx, fy);
        const float g10 = Grad2(Wrap(ix + 1, period), Wrap(iy, period), seed, fx - 1.0f, fy);
        const float g01 = Grad2(Wrap(ix, period), Wrap(iy + 1, period), seed, fx, fy - 1.0f);
        const float g11 = Grad2(Wrap(ix + 1, period), Wrap(iy + 1, period), seed, fx - 1.0f, fy - 1.0f);
        const float u = Fade(fx), v = Fade(fy);
        const float n = Lerp(Lerp(g00, g10, u), Lerp(g01, g11, u), v);
        // 2D gradient noise with unit gradients stays within about [-0.71, 0.71].
        return std::clamp(n * 0.7071f + 0.5f, 0.0f, 1.0f);
    }

    float PeriodicPerlinFbm2(float x, float y, uint32_t basePeriod, uint32_t octaves, uint32_t seed)
    {
        float sum = 0.0f, amplitude = 1.0f, norm = 0.0f;
        uint32_t period = basePeriod;
        for (uint32_t o = 0; o < octaves; ++o) {
            sum += amplitude * PeriodicPerlin2(x, y, period, seed + o * 101u);
            norm += amplitude;
            amplitude *= 0.5f;
            period *= 2u;
        }
        return sum / norm;
    }

    float PeriodicWorley2(float x, float y, uint32_t cells, uint32_t seed)
    {
        const float px = x * static_cast<float>(cells);
        const float py = y * static_cast<float>(cells);
        const int32_t ix = static_cast<int32_t>(std::floor(px));
        const int32_t iy = static_cast<int32_t>(std::floor(py));
        float best = 1e9f;
        for (int32_t dy = -1; dy <= 1; ++dy) {
            for (int32_t dx = -1; dx <= 1; ++dx) {
                float fp[3];
                FeaturePoint3(Wrap(ix + dx, cells), Wrap(iy + dy, cells), 0u, seed, fp);
                const float ex = static_cast<float>(ix + dx) + fp[0] - px;
                const float ey = static_cast<float>(iy + dy) + fp[1] - py;
                best = std::min(best, ex * ex + ey * ey);
            }
        }
        return std::min(std::sqrt(best), 1.0f);
    }
}
