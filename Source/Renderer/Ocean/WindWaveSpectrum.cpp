#include "WindWaveSpectrum.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace SasamiEngine::inline Renderer::Ocean
{
    namespace
    {
        constexpr float PI = 3.14159265358979f;
        constexpr float GAMMA = 3.3f;
        constexpr int BIN_SAMPLES = 16;
        constexpr size_t DIRECTION_PATTERN_COUNT = 8;
        constexpr float SWELL_DIRECTION_OFFSETS[DIRECTION_PATTERN_COUNT] = { 0.0f, 18.0f, -24.0f, 40.0f, -35.0f, 55.0f, -50.0f, 70.0f };
        constexpr float RIPPLE_DIRECTION_OFFSETS[4] = { 8.0f, -12.0f, 20.0f, -6.0f };

        double JonswapDensity(double w, double wp, double alpha, double g)
        {
            const double sigma = w <= wp ? 0.07 : 0.09;
            const double d = w - wp;
            const double r = std::exp(-(d * d) / (2.0 * sigma * sigma * wp * wp));
            const double ratio = wp / w;
            return alpha * g * g / std::pow(w, 5.0) * std::exp(-1.25 * ratio * ratio * ratio * ratio) *
                   std::pow(static_cast<double>(GAMMA), r);
        }

        // Donelan-Banner spreading width beta_s(w / w_p) (Horvath 2015 eq. 39-40).
        double DonelanBannerBeta(double ratio)
        {
            if (ratio < 0.95)
            {
                return 2.61 * std::pow(ratio, 1.3);
            }
            if (ratio < 1.6)
            {
                return 2.28 * std::pow(ratio, -1.3);
            }
            const double epsilon = -0.4 + 0.8393 * std::exp(-0.567 * std::log(ratio * ratio));
            return std::pow(10.0, epsilon);
        }

        // Inverse CDF of D(theta) = beta / (2 tanh(beta pi)) sech^2(beta theta) on [-pi, pi]:
        // CDF = (tanh(beta theta) + tanh(beta pi)) / (2 tanh(beta pi)).
        double SampleDonelanBanner(double beta, double u)
        {
            const double t = (2.0 * u - 1.0) * std::tanh(beta * PI);
            return std::atanh(std::clamp(t, -0.999999, 0.999999)) / beta;
        }

        // splitmix64 (Steele, Lea & Flood 2014): deterministic on every compiler, unlike std distributions.
        double NextUnit(uint64_t& state)
        {
            uint64_t z = (state += 0x9E3779B97F4A7C15ull);
            z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
            z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
            z ^= z >> 31;
            return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
        }
    }

    std::vector<GerstnerWave> BuildWindWaves(const WindWaveSpectrumSettings& settings, WindWaveSpectrumInfo* info)
    {
        const double g = GerstnerWaveSet::GRAVITY;
        const double U = (std::max)(settings.windSpeed, 0.5f);
        const double F = (std::max)(settings.fetch, 100.0f);
        const double wp = 22.0 * std::cbrt(g * g / (U * F));
        const double alpha = 0.076 * std::pow(U * U / (F * g), 0.22);

        std::vector<GerstnerWave> waves;
        const uint32_t n = settings.swellWaves;
        double sumSquares = 0.0;
        uint64_t rng = 0x5EA5EED0ull ^ (static_cast<uint64_t>(settings.seed) << 32);
        if (n > 0)
        {
            const double wLo = settings.minFrequencyRatio * wp;
            const double wHi = settings.maxFrequencyRatio * wp;
            for (uint32_t i = 0; i < n; ++i)
            {
                const double e0 = wLo * std::pow(wHi / wLo, static_cast<double>(i) / n);
                const double e1 = wLo * std::pow(wHi / wLo, static_cast<double>(i + 1) / n);
                const double w = std::sqrt(e0 * e1);
                const double dw = e1 - e0;

                double energy = 0.0;
                for (int s = 0; s < BIN_SAMPLES; ++s)
                {
                    const double ws = e0 + dw * (s + 0.5) / BIN_SAMPLES;
                    energy += JonswapDensity(ws, wp, alpha, g);
                }
                energy *= dw / BIN_SAMPLES;

                const double a = std::sqrt(2.0 * energy);
                sumSquares += a * a * 0.5;

                if (settings.directionalSamples > 0)
                {
                    // Energy split evenly over the samples: a_j = sqrt(2 E / M), so sum a_j^2 / 2 = E.
                    const uint32_t m = settings.directionalSamples;
                    const double aj = std::sqrt(2.0 * energy / m);
                    const double beta = DonelanBannerBeta(w / wp);
                    for (uint32_t j = 0; j < m; ++j)
                    {
                        const double u = (j + NextUnit(rng)) / m;
                        GerstnerWave wave;
                        wave.wavelength = static_cast<float>(2.0 * PI * g / (w * w));
                        wave.amplitude = static_cast<float>(aj);
                        wave.directionDeg = settings.windDirectionDeg + static_cast<float>(SampleDonelanBanner(beta, u) * 180.0 / PI);
                        wave.steepness = settings.spreadSteepness;
                        wave.gustResponse = 0.0f;
                        wave.phase = static_cast<float>(2.0 * PI * NextUnit(rng));
                        waves.push_back(wave);
                    }
                    continue;
                }

                GerstnerWave wave;
                wave.wavelength = static_cast<float>(2.0 * PI * g / (w * w));
                wave.amplitude = static_cast<float>(a);
                wave.directionDeg = settings.windDirectionDeg + SWELL_DIRECTION_OFFSETS[i % DIRECTION_PATTERN_COUNT];
                wave.steepness = (std::max)(0.7f - 0.1f * static_cast<float>(i), 0.25f);
                wave.gustResponse = 0.0f;
                waves.push_back(wave);
            }
        }

        const float windScale = static_cast<float>(U / 10.0);
        for (uint32_t j = 0; j < settings.rippleWaves; ++j)
        {
            GerstnerWave wave;
            wave.wavelength = settings.rippleWavelength * std::pow(0.72f, static_cast<float>(j));
            wave.amplitude = settings.rippleAmplitude * windScale * windScale * std::pow(0.7f, static_cast<float>(j));
            wave.directionDeg = settings.windDirectionDeg + RIPPLE_DIRECTION_OFFSETS[j % 4];
            wave.steepness = 0.3f;
            wave.gustResponse = 1.0f;
            if (settings.directionalSamples > 0)
            {
                wave.phase = static_cast<float>(2.0 * PI * NextUnit(rng));
            }
            waves.push_back(wave);
        }

        if (info)
        {
            info->peakOmega = static_cast<float>(wp);
            info->peakWavelength = static_cast<float>(2.0 * PI * g / (wp * wp));
            info->alpha = static_cast<float>(alpha);
            info->significantHeight = static_cast<float>(4.0 * std::sqrt(sumSquares));
            info->empiricalHeight = static_cast<float>(1.6e-3 * U * std::sqrt(F / g));
        }
        return waves;
    }

    uint32_t RunWindWaveSpectrumSelfTest(std::vector<std::string>* failures, uint32_t* total)
    {
        uint32_t passed = 0;
        uint32_t checks = 0;
        auto check = [&](bool ok, const std::string& what) {
            ++checks;
            if (ok)
            {
                ++passed;
            }
            else if (failures)
            {
                failures->push_back(what);
            }
        };

        const double g = GerstnerWaveSet::GRAVITY;

        // 1-2: default settings: peak wavelength from w_p, in the expected range for U=10, F=5000.
        WindWaveSpectrumSettings base;
        WindWaveSpectrumInfo baseInfo;
        const std::vector<GerstnerWave> baseWaves = BuildWindWaves(base, &baseInfo);
        {
            const double expected = 2.0 * PI * g / (static_cast<double>(baseInfo.peakOmega) * baseInfo.peakOmega);
            check(std::fabs(baseInfo.peakWavelength - expected) <= 1e-4 * expected, "peak wavelength != 2 pi g / wp^2");
            check(baseInfo.peakWavelength > 5.0f && baseInfo.peakWavelength < 15.0f, "peak wavelength outside 5..15 m");
        }

        // 3: bins carry most of the energy of the fetch-limited growth law.
        check(std::fabs(baseInfo.significantHeight - baseInfo.empiricalHeight) <= 0.35f * baseInfo.empiricalHeight,
              "significant height not within 35% of the empirical height");

        // 4-5: stronger wind -> longer and higher waves.
        {
            WindWaveSpectrumSettings stronger = base;
            stronger.windSpeed = 15.0f;
            WindWaveSpectrumInfo strongInfo;
            BuildWindWaves(stronger, &strongInfo);
            check(strongInfo.peakWavelength > baseInfo.peakWavelength, "U=15 peak wavelength not longer than U=10");
            check(strongInfo.significantHeight > baseInfo.significantHeight, "U=15 significant height not larger than U=10");
        }

        // 6: longer fetch -> longer peak wavelength.
        {
            WindWaveSpectrumSettings longer = base;
            longer.fetch = 20000.0f;
            WindWaveSpectrumInfo longInfo;
            BuildWindWaves(longer, &longInfo);
            check(longInfo.peakWavelength > baseInfo.peakWavelength, "fetch 20000 peak wavelength not longer than 5000");
        }

        // 7: directions follow the wind.
        {
            WindWaveSpectrumSettings turned = base;
            turned.windDirectionDeg = 90.0f;
            const std::vector<GerstnerWave> turnedWaves = BuildWindWaves(turned, nullptr);
            check(!turnedWaves.empty() && turnedWaves[0].directionDeg == 90.0f, "first wave direction != wind direction");
        }

        // 8-10: size, gust flags, finite positive amplitudes.
        {
            check(baseWaves.size() == static_cast<size_t>(base.swellWaves) + base.rippleWaves, "wave count != swell + ripples");
            bool flagsOk = true;
            bool amplitudesOk = true;
            for (size_t i = 0; i < baseWaves.size(); ++i)
            {
                const float expectedGust = i < base.swellWaves ? 0.0f : 1.0f;
                flagsOk = flagsOk && baseWaves[i].gustResponse == expectedGust;
                amplitudesOk = amplitudesOk && baseWaves[i].amplitude > 0.0f && std::isfinite(baseWaves[i].amplitude);
            }
            check(flagsOk, "gustResponse not 0 for swell / 1 for ripples");
            check(amplitudesOk, "amplitude not positive and finite");
        }

        // 11-12: directional spreading keeps the energy and stays around the wind.
        {
            WindWaveSpectrumSettings spread = base;
            spread.directionalSamples = 5;
            const std::vector<GerstnerWave> spreadWaves = BuildWindWaves(spread, nullptr);
            double energy = 0.0;
            double baseEnergy = 0.0;
            double cosSum = 0.0;
            for (size_t i = 0; i < base.swellWaves * spread.directionalSamples; ++i)
            {
                energy += 0.5 * spreadWaves[i].amplitude * spreadWaves[i].amplitude;
                cosSum += std::cos(spreadWaves[i].directionDeg * PI / 180.0f);
            }
            for (uint32_t i = 0; i < base.swellWaves; ++i)
            {
                baseEnergy += 0.5 * baseWaves[i].amplitude * baseWaves[i].amplitude;
            }
            check(spreadWaves.size() == base.swellWaves * spread.directionalSamples + base.rippleWaves &&
                      std::fabs(energy - baseEnergy) <= 1e-4 * baseEnergy,
                  "directional samples do not keep the bin energy");
            check(cosSum / (base.swellWaves * spread.directionalSamples) > 0.5, "spread directions not centred on the wind");
        }

        if (total)
        {
            *total = checks;
        }
        return passed;
    }
}
