#include "LoopedRippleField.h"

#include "RadixTwoFft.h"

#include "Common/Jobs/ParallelFor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr double TWO_PI = 6.283185307179586476925286766559;
        constexpr float GRAVITY = 9.81f;

        // Tessendorf 2001 eq. 40 with the small-wave damping of eq. 41.
        float PhillipsSpectrum(float kx, float kz, const LoopedRippleSettings& s)
        {
            const float k2 = kx * kx + kz * kz;
            if (k2 <= 0.0f)
            {
                return 0.0f;
            }
            const float k = std::sqrt(k2);
            if (static_cast<float>(TWO_PI) / k > s.maxWavelength)
            {
                return 0.0f;
            }
            const float dirRad = s.windDirectionDeg * static_cast<float>(TWO_PI / 360.0);
            const float alignment = (kx * std::cos(dirRad) + kz * std::sin(dirRad)) / k;
            // Waves moving against the wind are suppressed.
            if (alignment < 0.0f)
            {
                return 0.0f;
            }
            const float largest = s.windSpeed * s.windSpeed / GRAVITY;
            const float kL = k * largest;
            const float l = s.patchSize / static_cast<float>(s.resolution);
            return std::exp(-1.0f / (kL * kL)) / (k2 * k2) * alignment * alignment * std::exp(-k2 * l * l);
        }

        float MaxAbsDifference(const std::vector<float>& a, const std::vector<float>& b)
        {
            float worst = 0.0f;
            const size_t count = std::min(a.size(), b.size());
            for (size_t i = 0; i < count; ++i)
            {
                worst = std::max(worst, std::fabs(a[i] - b[i]));
            }
            return worst;
        }
    }

    void LoopedRippleField::Configure(const LoopedRippleSettings& settings)
    {
        m_settings = settings;
        const uint32_t n = m_settings.resolution;
        const size_t count = static_cast<size_t>(n) * n;
        const float length = m_settings.patchSize;

        m_h0.assign(count, std::complex<float>(0.0f, 0.0f));
        m_h0MinusConj.assign(count, std::complex<float>(0.0f, 0.0f));
        m_omega.assign(count, 0.0f);
        m_kx.assign(count, 0.0f);
        m_kz.assign(count, 0.0f);

        std::mt19937 rng(m_settings.seed);
        std::normal_distribution<float> gauss(0.0f, 1.0f);
        const float w0 = m_settings.loopSeconds > 0.0f ? static_cast<float>(TWO_PI) / m_settings.loopSeconds : 0.0f;

        uint32_t active = 0;
        for (uint32_t iz = 0; iz < n; ++iz)
        {
            const int sz = iz < n / 2 ? static_cast<int>(iz) : static_cast<int>(iz) - static_cast<int>(n);
            for (uint32_t ix = 0; ix < n; ++ix)
            {
                const int sx = ix < n / 2 ? static_cast<int>(ix) : static_cast<int>(ix) - static_cast<int>(n);
                const size_t idx = static_cast<size_t>(iz) * n + ix;
                const float kx = static_cast<float>(TWO_PI) * static_cast<float>(sx) / length;
                const float kz = static_cast<float>(TWO_PI) * static_cast<float>(sz) / length;
                const float xiR = gauss(rng);
                const float xiI = gauss(rng);
                // Nyquist bins are their own mirror, so i k h there is not real; drop them (the eq. 41 damping
                // leaves them at ~5e-5 of the peak anyway).
                const bool nyquist = ix == n / 2 || iz == n / 2;
                const float p = nyquist ? 0.0f : PhillipsSpectrum(kx, kz, m_settings);
                if (p > 0.0f)
                {
                    ++active;
                }
                // Tessendorf eq. 42.
                m_h0[idx] = std::complex<float>(xiR, xiI) * std::sqrt(p * 0.5f);
                m_kx[idx] = kx;
                m_kz[idx] = kz;

                float omega = std::sqrt(GRAVITY * std::sqrt(kx * kx + kz * kz));
                if (w0 > 0.0f)
                {
                    // Section 3.4: multiples of 2 pi / T repeat every T seconds.
                    omega = std::floor(omega / w0) * w0;
                }
                m_omega[idx] = omega;
            }
        }

        for (uint32_t iz = 0; iz < n; ++iz)
        {
            for (uint32_t ix = 0; ix < n; ++ix)
            {
                const size_t mirror = static_cast<size_t>((n - iz) % n) * n + (n - ix) % n;
                m_h0MinusConj[static_cast<size_t>(iz) * n + ix] = std::conj(m_h0[mirror]);
            }
        }

        m_work.assign(count, std::complex<float>(0.0f, 0.0f));
        m_slopes.assign(count * 2, 0.0f);

        m_stats = LoopedRippleStats();
        m_stats.activeWaves = active;
        Evaluate(0.0f);
        const float variance = m_stats.slopeVariance;
        const float scale = variance > 0.0f ? m_settings.rmsSlope / std::sqrt(variance) : 0.0f;
        for (size_t i = 0; i < count; ++i)
        {
            m_h0[i] *= scale;
            m_h0MinusConj[i] *= scale;
        }
        m_stats.amplitudeScale = scale;
        Evaluate(0.0f);
    }

    void LoopedRippleField::Evaluate(float time, bool parallel)
    {
        const auto start = std::chrono::steady_clock::now();
        const uint32_t n = m_settings.resolution;

        auto fillRow = [this, n, time](uint32_t iz)
        {
            for (uint32_t ix = 0; ix < n; ++ix)
            {
                const size_t idx = static_cast<size_t>(iz) * n + ix;
                const float phase = static_cast<float>(static_cast<double>(m_omega[idx]) * static_cast<double>(time));
                const std::complex<float> e = std::polar(1.0f, phase);
                // Tessendorf eq. 43, then eq. 20: d/dx -> i kx, d/dz -> i kz; sx + i sz packed in one transform.
                const std::complex<float> h = m_h0[idx] * e + m_h0MinusConj[idx] * std::conj(e);
                const std::complex<float> dx = std::complex<float>(0.0f, m_kx[idx]) * h;
                const std::complex<float> dz = std::complex<float>(0.0f, m_kz[idx]) * h;
                m_work[idx] = dx + std::complex<float>(0.0f, 1.0f) * dz;
            }
        };

        if (parallel)
        {
            Common::JobSystem::ParallelFor(n, [&](uint32_t i) { fillRow(i); });
        }
        else
        {
            for (uint32_t iz = 0; iz < n; ++iz)
            {
                fillRow(iz);
            }
        }

        Fft2DInPlace(m_work, n, true, parallel);

        const size_t count = static_cast<size_t>(n) * n;
        double sum = 0.0;
        for (size_t i = 0; i < count; ++i)
        {
            const float sx = m_work[i].real();
            const float sz = m_work[i].imag();
            m_slopes[2 * i] = sx;
            m_slopes[2 * i + 1] = sz;
            sum += static_cast<double>(sx) * sx + static_cast<double>(sz) * sz;
        }
        m_stats.slopeVariance = static_cast<float>(sum / static_cast<double>(count));
        m_stats.evaluateMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    LoopedRippleCheck CheckLoopedRipples(const LoopedRippleSettings& settings, float time)
    {
        LoopedRippleCheck result;

        constexpr uint32_t CHECK_N = 16;
        std::mt19937 rng(7u);
        std::uniform_real_distribution<float> dist(-1.0f, 1.0f);
        std::vector<std::complex<float>> grid(static_cast<size_t>(CHECK_N) * CHECK_N);
        for (auto& v : grid)
        {
            const float re = dist(rng);
            const float im = dist(rng);
            v = std::complex<float>(re, im);
        }
        const std::vector<std::complex<float>> reference = DirectInverseDft2D(grid, CHECK_N);
        Fft2DInPlace(grid, CHECK_N, true, false);
        for (size_t i = 0; i < grid.size(); ++i)
        {
            result.fftMaxError = std::max(result.fftMaxError, std::abs(grid[i] - reference[i]));
        }

        LoopedRippleField field;
        field.Configure(settings);
        field.Evaluate(time);
        const std::vector<float> now = field.Slopes();
        if (settings.loopSeconds > 0.0f)
        {
            field.Evaluate(time + settings.loopSeconds);
            result.loopMaxError = MaxAbsDifference(now, field.Slopes());
        }

        field.Evaluate(time, false);
        const std::vector<float> serial = field.Slopes();
        field.Evaluate(time, true);
        result.parallelMaxError = MaxAbsDifference(serial, field.Slopes());
        return result;
    }
}
