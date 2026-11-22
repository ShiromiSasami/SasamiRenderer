#pragma once

#include <complex>
#include <cstdint>
#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    // Stage 4c: short wind waves for per-pixel ocean normals (OceanSurfaceRenderPass ripples).
    // Tessendorf 2001 "Simulating Ocean Water": Phillips spectrum (eq. 40) with the small-wave damping
    // exp(-k^2 l^2) (eq. 41), Gaussian h0 (eq. 42), h(k,t) = h0(k) e^{i w t} + conj(h0(-k)) e^{-i w t}
    // (eq. 43), deep-water dispersion w = sqrt(g k) quantised to multiples of 2 pi / T so the field
    // repeats every T seconds (section 3.4, "Making a looping time sequence"). Slopes come from the
    // spectral derivative i k h (eq. 20) through one complex inverse FFT: sx in the real part, sz in the
    // imaginary part (both fields are real, so they share one transform).
    // Deviations: waves longer than maxWavelength are removed (the Gerstner swell and the vertex mesh
    // already carry them), and the amplitude is not Phillips' A but is rescaled so the RMS slope
    // sqrt(mean(sx^2 + sz^2)) equals rmsSlope at t = 0.
    struct LoopedRippleSettings
    {
        uint32_t resolution = 256;     // power of two
        float patchSize = 20.0f;       // m, one tile
        float windSpeed = 8.0f;        // m/s (Phillips L = V^2 / g)
        float windDirectionDeg = 0.0f; // 0 = +x, waves travel with the wind
        float maxWavelength = 6.0f;    // m; longer waves are dropped
        float rmsSlope = 0.12f;
        float loopSeconds = 16.0f;     // <= 0: no quantisation
        uint32_t seed = 1u;
    };

    struct LoopedRippleStats
    {
        uint32_t activeWaves = 0;      // spectrum bins with non-zero h0
        float amplitudeScale = 0.0f;   // factor applied to the Phillips amplitudes to reach rmsSlope
        float evaluateMs = 0.0f;       // last Evaluate
        float slopeVariance = 0.0f;    // mean(sx^2 + sz^2) of the last Evaluate
    };

    class LoopedRippleField
    {
    public:
        // Builds h0 and the quantised frequencies. Deterministic for a given settings value.
        void Configure(const LoopedRippleSettings& settings);
        // Fills Slopes() for time t (seconds): resolution^2 float2 (dh/dx, dh/dz), row-major in z
        // (index = iz * resolution + ix), texel centre ix at x = ix * patchSize / resolution.
        void Evaluate(float time, bool parallel = true);

        const std::vector<float>& Slopes() const { return m_slopes; }
        const LoopedRippleSettings& Settings() const { return m_settings; }
        const LoopedRippleStats& Stats() const { return m_stats; }
        bool IsConfigured() const { return !m_h0.empty(); }

    private:
        LoopedRippleSettings m_settings;
        LoopedRippleStats m_stats;
        std::vector<std::complex<float>> m_h0;        // h0(k) per bin, bin (iz, ix) <-> k = 2 pi (sx, sz) / L
        std::vector<std::complex<float>> m_h0MinusConj; // conj(h0(-k)) per bin
        std::vector<float> m_omega;                    // quantised w(k) per bin
        std::vector<float> m_kx;
        std::vector<float> m_kz;
        std::vector<std::complex<float>> m_work;
        std::vector<float> m_slopes;
    };

    // `cinema.ripple check`: FFT vs direct DFT (n = 16, random input) and loop error of the slopes.
    struct LoopedRippleCheck
    {
        float fftMaxError = 0.0f;      // max |FFT - DFT| over the grid
        float loopMaxError = 0.0f;     // max |slopes(t) - slopes(t + loopSeconds)|
        float parallelMaxError = 0.0f; // max |parallel - serial| Evaluate (expected 0)
    };
    LoopedRippleCheck CheckLoopedRipples(const LoopedRippleSettings& settings, float time);
}
