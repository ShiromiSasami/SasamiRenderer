#include "CinemaSunsetSky.h"

#include "Common/Jobs/ParallelFor.h"

#include <algorithm>
#include <chrono>
#include <thread>
#include <cmath>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        // Earth-like atmosphere of Bruneton 2017 ("Precomputed Atmospheric Scattering: a New
        // Implementation") as used by Hillaire 2020; lengths in km, coefficients per km.
        constexpr float kPi = 3.14159265358979f;
        constexpr float kGroundRadius = 6360.0f;
        constexpr float kTopRadius = 6460.0f;
        constexpr float kRayleighScattering[3] = { 5.802e-3f, 13.558e-3f, 33.1e-3f };
        constexpr float kRayleighHeight = 8.0f;
        constexpr float kMieScattering = 3.996e-3f;
        constexpr float kMieExtinction = 4.40e-3f;
        constexpr float kMieHeight = 1.2f;
        constexpr float kMieG = 0.8f;
        constexpr float kOzoneAbsorption[3] = { 0.650e-3f, 1.881e-3f, 0.085e-3f };
        constexpr float kOzoneCentre = 25.0f;
        constexpr float kOzoneHalfWidth = 15.0f;
        // Optical depth stored for rays that hit the ground: large enough that exp() gives 0.
        constexpr float kOpaqueDepth = 1.0e4f;

        constexpr uint32_t kLutAltitudes = 128;
        constexpr uint32_t kLutCosines = 512;
        constexpr uint32_t kLutSteps = 64;

        struct Density
        {
            float rayleigh;
            float mie;
            float ozone;
        };

        Density DensityAt(float altitude, float mieScale)
        {
            Density d;
            d.rayleigh = std::exp(-altitude / kRayleighHeight);
            d.mie = mieScale * std::exp(-altitude / kMieHeight);
            d.ozone = (std::max)(0.0f, 1.0f - std::fabs(altitude - kOzoneCentre) / kOzoneHalfWidth);
            return d;
        }

        // Distance from radius r along cos-zenith mu to the sphere of radius R (r <= R).
        float DistanceToSphere(float r, float mu, float R)
        {
            const float disc = r * r * (mu * mu - 1.0f) + R * R;
            return -r * mu + std::sqrt((std::max)(disc, 0.0f));
        }

        bool HitsGround(float r, float mu)
        {
            return mu < 0.0f && r * r * (mu * mu - 1.0f) + kGroundRadius * kGroundRadius >= 0.0f;
        }

        // Optical depth (integrated densities) from (altitude, mu) to the top of the atmosphere.
        class OpticalDepthTable
        {
        public:
            void Build(float mieScale)
            {
                m_values.resize(size_t(kLutAltitudes) * kLutCosines);
                Common::JobSystem::ParallelFor(kLutAltitudes, [&](uint32_t ai) {
                    const float altitude = AltitudeOf(ai);
                    const float r = kGroundRadius + altitude;
                    for (uint32_t ci = 0; ci < kLutCosines; ++ci)
                    {
                        const float mu = -1.0f + 2.0f * float(ci) / float(kLutCosines - 1);
                        Density sum{ 0.0f, 0.0f, 0.0f };
                        if (HitsGround(r, mu))
                        {
                            sum = { kOpaqueDepth, kOpaqueDepth, kOpaqueDepth };
                        }
                        else
                        {
                            const float length = DistanceToSphere(r, mu, kTopRadius);
                            const float dt = length / float(kLutSteps);
                            for (uint32_t s = 0; s < kLutSteps; ++s)
                            {
                                const float t = (float(s) + 0.5f) * dt;
                                const float rs = std::sqrt(r * r + t * t + 2.0f * r * mu * t);
                                const Density d = DensityAt(rs - kGroundRadius, mieScale);
                                sum.rayleigh += d.rayleigh * dt;
                                sum.mie += d.mie * dt;
                                sum.ozone += d.ozone * dt;
                            }
                        }
                        m_values[size_t(ai) * kLutCosines + ci] = sum;
                    }
                });
            }

            Density Lookup(float altitude, float mu) const
            {
                const float top = kTopRadius - kGroundRadius;
                const float a = std::sqrt(std::clamp(altitude / top, 0.0f, 1.0f)) * float(kLutAltitudes - 1);
                const float c = std::clamp((mu + 1.0f) * 0.5f, 0.0f, 1.0f) * float(kLutCosines - 1);
                const uint32_t a0 = (std::min)(uint32_t(a), kLutAltitudes - 2);
                const uint32_t c0 = (std::min)(uint32_t(c), kLutCosines - 2);
                const float fa = a - float(a0);
                const float fc = c - float(c0);
                auto at = [&](uint32_t ai, uint32_t ci) -> const Density& { return m_values[size_t(ai) * kLutCosines + ci]; };
                auto mix = [](const Density& x, const Density& y, float f) {
                    return Density{ x.rayleigh + (y.rayleigh - x.rayleigh) * f, x.mie + (y.mie - x.mie) * f,
                                    x.ozone + (y.ozone - x.ozone) * f };
                };
                return mix(mix(at(a0, c0), at(a0, c0 + 1), fc), mix(at(a0 + 1, c0), at(a0 + 1, c0 + 1), fc), fa);
            }

        private:
            // sqrt spacing: more rows near the ground, where the density changes fastest.
            static float AltitudeOf(uint32_t ai)
            {
                const float x = float(ai) / float(kLutAltitudes - 1);
                return x * x * (kTopRadius - kGroundRadius);
            }

            std::vector<Density> m_values;
        };

        void Transmittance(const Density& depth, float out[3])
        {
            for (int c = 0; c < 3; ++c)
            {
                const float tau = kRayleighScattering[c] * depth.rayleigh + kMieExtinction * depth.mie +
                                  kOzoneAbsorption[c] * depth.ozone;
                out[c] = std::exp(-tau);
            }
        }

        float RayleighPhase(float cosTheta)
        {
            return 3.0f / (16.0f * kPi) * (1.0f + cosTheta * cosTheta);
        }

        // Cornette-Shanks, as in Bruneton 2017 / Hillaire 2020.
        float MiePhase(float cosTheta)
        {
            const float g2 = kMieG * kMieG;
            const float k = 3.0f / (8.0f * kPi) * (1.0f - g2) / (2.0f + g2);
            const float denom = 1.0f + g2 - 2.0f * kMieG * cosTheta;
            return k * (1.0f + cosTheta * cosTheta) / (denom * std::sqrt(denom));
        }

        // Single-scattered radiance per unit sun irradiance along an upward (or horizontal) view ray.
        void InScattered(const OpticalDepthTable& table, const SunsetSkySettings& s, const float dir[3],
                         const float toSun[3], float out[3])
        {
            const float r0 = kGroundRadius + s.viewerAltitude * 1.0e-3f;
            const float mu = dir[1];
            const float length = DistanceToSphere(r0, mu, kTopRadius);
            const float cosTheta = dir[0] * toSun[0] + dir[1] * toSun[1] + dir[2] * toSun[2];
            const float phaseR = RayleighPhase(cosTheta);
            const float phaseM = MiePhase(cosTheta);
            const uint32_t steps = (std::max)(s.viewSteps, 4u);
            Density view{ 0.0f, 0.0f, 0.0f };
            float sum[3] = { 0.0f, 0.0f, 0.0f };
            float previousT = 0.0f;
            for (uint32_t i = 0; i < steps; ++i)
            {
                // Quadratic spacing: short steps near the viewer where the air is densest.
                const float x = (float(i) + 1.0f) / float(steps);
                const float t = length * x * x;
                const float dt = t - previousT;
                const float tm = 0.5f * (t + previousT);
                previousT = t;
                const float p[3] = { dir[0] * tm, r0 + dir[1] * tm, dir[2] * tm };
                const float r = std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
                const float altitude = r - kGroundRadius;
                const Density d = DensityAt(altitude, s.mieScale);
                const Density half{ view.rayleigh + 0.5f * d.rayleigh * dt, view.mie + 0.5f * d.mie * dt,
                                    view.ozone + 0.5f * d.ozone * dt };
                view.rayleigh += d.rayleigh * dt;
                view.mie += d.mie * dt;
                view.ozone += d.ozone * dt;
                const float muSun = (p[0] * toSun[0] + p[1] * toSun[1] + p[2] * toSun[2]) / r;
                const Density sun = table.Lookup(altitude, muSun);
                const Density total{ half.rayleigh + sun.rayleigh, half.mie + sun.mie, half.ozone + sun.ozone };
                float transmittance[3];
                Transmittance(total, transmittance);
                for (int c = 0; c < 3; ++c)
                {
                    const float scattering = kRayleighScattering[c] * d.rayleigh * phaseR + kMieScattering * d.mie * phaseM;
                    sum[c] += transmittance[c] * scattering * dt;
                }
            }
            std::copy(sum, sum + 3, out);
        }
    }

    struct SunsetSkyOpticalDepthTable
    {
        OpticalDepthTable table;
    };

    void SunsetSkyAtmosphere::Build(float mieScale)
    {
        auto table = std::make_shared<SunsetSkyOpticalDepthTable>();
        table->table.Build(mieScale);
        m_table = std::move(table);
        m_mieScale = mieScale;
    }

    void SunsetSkyAtmosphere::Transmittance(float altitudeKm, float mu, float out[3]) const
    {
        if (!m_table)
        {
            out[0] = out[1] = out[2] = 1.0f;
            return;
        }
        ::SasamiEngine::Sample::Cinema::Transmittance(m_table->table.Lookup(altitudeKm, mu), out);
    }

    SunsetSky BuildSunsetSky(const SunsetSkySettings& settings, const float toSun[3], const SunsetSkyAtmosphere* atmosphere)
    {
        const auto start = std::chrono::steady_clock::now();
        SunsetSky sky;
        sky.width = (std::max)(settings.width, 8u);
        sky.height = (std::max)(settings.height, 4u);
        sky.rgb.assign(size_t(sky.width) * sky.height * 3, 0.0f);

        OpticalDepthTable localTable;
        const bool shared = atmosphere && atmosphere->IsBuilt() && atmosphere->MieScale() == settings.mieScale;
        if (!shared)
        {
            localTable.Build(settings.mieScale);
        }
        const OpticalDepthTable& table = shared ? atmosphere->Table()->table : localTable;

        const float viewerAltitudeKm = settings.viewerAltitude * 1.0e-3f;
        Transmittance(table.Lookup(viewerAltitudeKm, toSun[1]), sky.sunTransmittance);

        // Flat ground lit by the attenuated sun, Lambertian.
        float ground[3];
        for (int c = 0; c < 3; ++c)
        {
            ground[c] = settings.groundAlbedo / kPi * settings.sunIrradiance * sky.sunTransmittance[c] *
                        (std::max)(toSun[1], 0.0f);
        }
        const float scale = settings.sunIrradiance * settings.skyScale;
        const float discCos = std::cos(settings.sunDiscRadius);
        const float texelAngle = 2.0f * kPi / float(sky.width);
        const float discEdgeCos = std::cos(settings.sunDiscRadius + texelAngle);
        const float discRadiance = settings.sunIrradiance / (kPi * settings.sunDiscRadius * settings.sunDiscRadius);

        std::vector<float> rowMax(sky.height, 0.0f);
        std::vector<double> rowLum(sky.height, 0.0);
        const auto bakeRow = [&](uint32_t y) {
            const float theta = (float(y) + 0.5f) / float(sky.height) * kPi;
            const float cosT = std::cos(theta);
            const float sinT = std::sin(theta);
            for (uint32_t x = 0; x < sky.width; ++x)
            {
                const float phi = ((float(x) + 0.5f) / float(sky.width) - 0.5f) * 2.0f * kPi;
                const float dir[3] = { sinT * std::cos(phi), cosT, sinT * std::sin(phi) };
                float colour[3];
                if (dir[1] >= 0.0f)
                {
                    InScattered(table, settings, dir, toSun, colour);
                    for (int c = 0; c < 3; ++c)
                    {
                        colour[c] *= scale;
                    }
                }
                else
                {
                    // Below the horizon: the horizon sky fading into the ground over ~5 degrees, so the
                    // skybox seen past the edge of the sea mesh has no hard line.
                    const float horizontal[3] = { std::cos(phi), 0.0f, std::sin(phi) };
                    float horizon[3];
                    InScattered(table, settings, horizontal, toSun, horizon);
                    const float f = (std::min)(1.0f, -dir[1] / 0.08f);
                    const float w = f * f * (3.0f - 2.0f * f);
                    for (int c = 0; c < 3; ++c)
                    {
                        colour[c] = horizon[c] * scale * (1.0f - w) + ground[c] * w;
                    }
                }
                rowMax[y] = (std::max)(rowMax[y], (std::max)(colour[0], (std::max)(colour[1], colour[2])));

                const float cosSun = dir[0] * toSun[0] + dir[1] * toSun[1] + dir[2] * toSun[2];
                if (cosSun > discEdgeCos && dir[1] >= 0.0f)
                {
                    // One-texel soft edge; the disc is enlarged and capped (see SunsetSkySettings).
                    const float edge = std::clamp((cosSun - discEdgeCos) / (discCos - discEdgeCos), 0.0f, 1.0f);
                    const float disc = (std::min)(discRadiance, settings.sunDiscMax) * edge;
                    for (int c = 0; c < 3; ++c)
                    {
                        colour[c] += disc * sky.sunTransmittance[c];
                    }
                }
                if (dir[1] >= 0.0f)
                {
                    rowLum[y] += (0.2126f * colour[0] + 0.7152f * colour[1] + 0.0722f * colour[2]) * sinT;
                }
                float* out = &sky.rgb[(size_t(y) * sky.width + x) * 3];
                std::copy(colour, colour + 3, out);
            }
        };
        if (settings.bakeThreads == 0)
        {
            Common::JobSystem::ParallelFor(sky.height, [&](uint32_t y) { bakeRow(y); });
        }
        else
        {
            // Own threads, interleaved rows: a background bake must not occupy every JobSystem worker,
            // or the frame's ParallelFor jobs queue behind it (fps fell from ~100 to ~11 that way).
            std::vector<std::thread> threads;
            for (uint32_t t = 0; t < settings.bakeThreads; ++t)
            {
                threads.emplace_back([&, t]() {
                    for (uint32_t y = t; y < sky.height; y += settings.bakeThreads)
                    {
                        bakeRow(y);
                    }
                });
            }
            for (std::thread& thread : threads)
            {
                thread.join();
            }
        }
        sky.maxRadiance = *std::max_element(rowMax.begin(), rowMax.end());
        // Summed serially in row order, so the mean does not depend on the job schedule.
        double lumSum = 0.0;
        double weightSum = 0.0;
        for (uint32_t y = 0; y < sky.height; ++y)
        {
            const float theta = (float(y) + 0.5f) / float(sky.height) * kPi;
            if (std::cos(theta) >= 0.0f)
            {
                lumSum += rowLum[y];
                weightSum += double(std::sin(theta)) * sky.width;
            }
        }
        sky.meanRadiance = weightSum > 0.0 ? float(lumSum / weightSum) : 0.0f;
        sky.buildMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
        return sky;
    }
}
