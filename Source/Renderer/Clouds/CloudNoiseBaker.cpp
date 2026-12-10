#include "Renderer/Clouds/CloudNoiseBaker.h"

#include "Renderer/Clouds/TileableNoise.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

namespace SasamiEngine::inline Renderer::Clouds
{
    namespace
    {
        // Own threads instead of the JobSystem: the bake runs on a background thread (see
        // CloudNoiseTextures) and must not compete with, or wait on, frame and boot jobs.
        template <typename Func>
        void ParallelRows(uint32_t count, Func&& fn)
        {
            const uint32_t threads = std::max(1u, std::min(count, std::thread::hardware_concurrency() / 2u));
            std::vector<std::thread> pool;
            pool.reserve(threads);
            for (uint32_t t = 0; t < threads; ++t) {
                pool.emplace_back([&, t]() {
                    for (uint32_t i = t; i < count; i += threads) {
                        fn(i);
                    }
                });
            }
            for (std::thread& th : pool) {
                th.join();
            }
        }

        float Saturate(float v)
        {
            return std::clamp(v, 0.0f, 1.0f);
        }

        // Inverted Worley fbm with the 0.625 / 0.25 / 0.125 octave weights of Schneider 2015.
        float InvertedWorleyFbm3(float x, float y, float z, uint32_t cells, uint32_t seed)
        {
            const float a = 1.0f - PeriodicWorley3(x, y, z, cells, seed);
            const float b = 1.0f - PeriodicWorley3(x, y, z, cells * 2u, seed + 1u);
            const float c = 1.0f - PeriodicWorley3(x, y, z, cells * 4u, seed + 2u);
            return a * 0.625f + b * 0.25f + c * 0.125f;
        }

        float ShapeTexel(float x, float y, float z, uint32_t seed)
        {
            // Perlin-Worley: billowy Perlin fbm (|2n - 1| folded, inverted) dilated by Worley,
            // remap(perlin, 0, 1, worley, 1) as in the Nubis talk.
            const float perlin = PeriodicPerlinFbm3(x, y, z, 4u, 4u, seed);
            // Billowy Perlin |2n - 1| (sebh's TileableVolumeNoise / the Nubis shadertoys); x3
            // because the fbm sum stays close to 0.5.
            const float billow = Saturate(std::fabs(perlin * 2.0f - 1.0f) * 3.0f);
            const float worleyBase = InvertedWorleyFbm3(x, y, z, 4u, seed + 10u);
            const float perlinWorley = Remap(billow, 0.0f, 1.0f, worleyBase, 1.0f);
            // GBA: Worley fbm at increasing frequency, combined as the shader of the talk does.
            const float lowFreqFbm = InvertedWorleyFbm3(x, y, z, 8u, seed + 20u);
            return Saturate(Remap(perlinWorley, lowFreqFbm - 1.0f, 1.0f, 0.0f, 1.0f));
        }

        float DetailTexel(float x, float y, float z, uint32_t seed)
        {
            return Saturate(InvertedWorleyFbm3(x, y, z, 2u, seed + 30u));
        }

        void BakeVolume(uint32_t size, std::vector<float>& out, float (*texel)(float, float, float, uint32_t),
                        uint32_t seed)
        {
            out.assign(static_cast<size_t>(size) * size * size, 0.0f);
            const float inv = 1.0f / static_cast<float>(size);
            ParallelRows(size, [&](uint32_t z) {
                const float fz = (static_cast<float>(z) + 0.5f) * inv;
                for (uint32_t y = 0; y < size; ++y) {
                    const float fy = (static_cast<float>(y) + 0.5f) * inv;
                    float* row = out.data() + (static_cast<size_t>(z) * size + y) * size;
                    for (uint32_t x = 0; x < size; ++x) {
                        row[x] = texel((static_cast<float>(x) + 0.5f) * inv, fy, fz, seed);
                    }
                }
            });
        }

        void BakeWeather(uint32_t size, std::vector<uint8_t>& out, uint32_t seed)
        {
            out.assign(static_cast<size_t>(size) * size * 4u, 0u);
            const float inv = 1.0f / static_cast<float>(size);
            ParallelRows(size, [&](uint32_t y) {
                const float fy = (static_cast<float>(y) + 0.5f) * inv;
                for (uint32_t x = 0; x < size; ++x) {
                    const float fx = (static_cast<float>(x) + 0.5f) * inv;
                    // Coverage: low-frequency Perlin fbm sharpened by inverted Worley so that it
                    // forms separate cloud fields instead of a uniform haze.
                    const float perlin = PeriodicPerlinFbm2(fx, fy, 4u, 4u, seed + 40u);
                    const float cells = 1.0f - PeriodicWorley2(fx, fy, 6u, seed + 41u);
                    const float coverage = Saturate(Remap(perlin * 0.6f + cells * 0.4f, 0.5f, 0.75f, 0.0f, 1.0f));
                    // Type: an independent, smoother field.
                    const float type = Saturate(Remap(PeriodicPerlinFbm2(fx, fy, 2u, 3u, seed + 50u), 0.3f, 0.7f, 0.0f, 1.0f));
                    uint8_t* px = out.data() + (static_cast<size_t>(y) * size + x) * 4u;
                    px[0] = static_cast<uint8_t>(std::lround(coverage * 255.0f));
                    px[1] = static_cast<uint8_t>(std::lround(type * 255.0f));
                    px[2] = 0u;
                    px[3] = 255u;
                }
            });
        }

        // Contrast stretch: maps the 2nd..98th percentile to 0..1. Combined Perlin-Worley sits in
        // a narrow band near 1 (measured: [0.71, 1], mean 0.95 at 32^3), which made the coverage
        // remap an on/off switch; the stretch is our own step, not in the talk.
        void StretchToPercentiles(std::vector<float>& v)
        {
            if (v.size() < 2) {
                return;
            }
            std::vector<float> sorted = v;
            const size_t lo = sorted.size() / 50;
            const size_t hi = sorted.size() - 1 - sorted.size() / 50;
            std::nth_element(sorted.begin(), sorted.begin() + lo, sorted.end());
            const float l = sorted[lo];
            std::nth_element(sorted.begin(), sorted.begin() + hi, sorted.end());
            const float h = sorted[hi];
            if (h - l < 1e-6f) {
                return;
            }
            for (float& f : v) {
                f = Saturate((f - l) / (h - l));
            }
        }

        bool AllUnit(const std::vector<float>& v)
        {
            return std::all_of(v.begin(), v.end(), [](float f) { return std::isfinite(f) && f >= 0.0f && f <= 1.0f; });
        }

        void MinMaxMean(const std::vector<float>& v, float& lo, float& hi, double& mean)
        {
            lo = 1e9f;
            hi = -1e9f;
            mean = 0.0;
            for (float f : v) {
                lo = std::min(lo, f);
                hi = std::max(hi, f);
                mean += f;
            }
            mean = v.empty() ? 0.0 : mean / static_cast<double>(v.size());
        }
    }

    CloudNoiseVolumes BakeCloudNoise(const CloudNoiseBakeSettings& settings)
    {
        const auto start = std::chrono::steady_clock::now();
        CloudNoiseVolumes volumes;
        volumes.shapeSize = settings.shapeSize;
        volumes.detailSize = settings.detailSize;
        volumes.weatherSize = settings.weatherSize;
        BakeVolume(settings.shapeSize, volumes.shape, &ShapeTexel, settings.seed);
        BakeVolume(settings.detailSize, volumes.detail, &DetailTexel, settings.seed);
        StretchToPercentiles(volumes.shape);
        StretchToPercentiles(volumes.detail);
        BakeWeather(settings.weatherSize, volumes.weather, settings.seed);
        volumes.bakeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return volumes;
    }

    bool RunCloudNoiseSelfTest(std::string& outReport)
    {
        uint32_t checks = 0;
        std::string failures;
        auto check = [&](bool ok, const char* name) {
            ++checks;
            if (!ok) {
                failures += std::string(" ") + name;
            }
        };

        // Periodicity: a primitive evaluated at x and x + 1 must agree (to float rounding of
        // the lattice coordinate).
        const float p[3] = { 0.137f, 0.618f, 0.291f };
        float maxPeriodErr = 0.0f;
        for (uint32_t axis = 0; axis < 3; ++axis) {
            float q[3] = { p[0], p[1], p[2] };
            q[axis] += 1.0f;
            maxPeriodErr = std::max(maxPeriodErr, std::fabs(PeriodicPerlin3(p[0], p[1], p[2], 5u, 7u) -
                                                            PeriodicPerlin3(q[0], q[1], q[2], 5u, 7u)));
            maxPeriodErr = std::max(maxPeriodErr, std::fabs(PeriodicWorley3(p[0], p[1], p[2], 5u, 7u) -
                                                            PeriodicWorley3(q[0], q[1], q[2], 5u, 7u)));
        }
        maxPeriodErr = std::max(maxPeriodErr, std::fabs(PeriodicPerlin2(p[0], p[1], 3u, 9u) - PeriodicPerlin2(p[0] + 1.0f, p[1], 3u, 9u)));
        maxPeriodErr = std::max(maxPeriodErr, std::fabs(PeriodicWorley2(p[0], p[1], 3u, 9u) - PeriodicWorley2(p[0], p[1] + 1.0f, 3u, 9u)));
        check(maxPeriodErr < 1e-4f, "period");

        // A feature point sits inside its own cell, so F1 is 0 there and at most sqrt(3) cells
        // anywhere (clamped to 1).
        check(PeriodicWorley3(0.5f, 0.5f, 0.5f, 1u, 3u) <= 1.0f, "worleyRange");

        CloudNoiseBakeSettings tiny;
        tiny.shapeSize = 32;
        tiny.detailSize = 16;
        tiny.weatherSize = 64;
        const CloudNoiseVolumes v = BakeCloudNoise(tiny);
        check(v.shape.size() == 32u * 32u * 32u && v.detail.size() == 16u * 16u * 16u && v.weather.size() == 64u * 64u * 4u, "sizes");
        check(AllUnit(v.shape), "shapeRange");
        check(AllUnit(v.detail), "detailRange");

        float shapeLo, shapeHi, detailLo, detailHi;
        double shapeMean, detailMean;
        MinMaxMean(v.shape, shapeLo, shapeHi, shapeMean);
        MinMaxMean(v.detail, detailLo, detailHi, detailMean);
        // After the stretch the range is [0, 1] by construction; the mean must stay inside so
        // the volume is not a near-binary mask.
        check(shapeHi - shapeLo > 0.9f && shapeMean > 0.25 && shapeMean < 0.75, "shapeContrast");
        check(detailHi - detailLo > 0.9f && detailMean > 0.25 && detailMean < 0.75, "detailContrast");

        // Tiling of the baked volume: texel 0 and texel N-1 are neighbours across the wrap, so
        // their difference should look like any other neighbour pair, not like a seam.
        double edgeDiff = 0.0, innerDiff = 0.0;
        const uint32_t n = v.shapeSize;
        for (uint32_t z = 0; z < n; ++z) {
            for (uint32_t y = 0; y < n; ++y) {
                const float* row = v.shape.data() + (static_cast<size_t>(z) * n + y) * n;
                edgeDiff += std::fabs(row[0] - row[n - 1]);
                innerDiff += std::fabs(row[n / 2] - row[n / 2 - 1]);
            }
        }
        check(edgeDiff < innerDiff * 2.0 + 1e-3, "shapeSeam");

        uint32_t coveredTexels = 0;
        for (size_t i = 0; i < v.weather.size(); i += 4) {
            coveredTexels += v.weather[i] > 0 ? 1u : 0u;
        }
        const float coveredFrac = static_cast<float>(coveredTexels) / static_cast<float>(64u * 64u);
        check(coveredFrac > 0.1f && coveredFrac < 0.95f, "weatherCoverage");

        char buffer[256];
        std::snprintf(buffer, sizeof(buffer),
                      " periodErr=%.2e shape=[%.3f,%.3f] mean=%.3f detail=[%.3f,%.3f] mean=%.3f seam=%.3f/%.3f covered=%.2f",
                      maxPeriodErr, shapeLo, shapeHi, shapeMean, detailLo, detailHi, detailMean,
                      edgeDiff / (n * n), innerDiff / (n * n), coveredFrac);
        outReport = (failures.empty() ? "OK checks=" : "ERR checks=") + std::to_string(checks) +
                    (failures.empty() ? "" : " failed:" + failures) + buffer;
        return failures.empty();
    }
}
