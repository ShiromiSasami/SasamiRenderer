#pragma once

#include <complex>
#include <cstdint>
#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    // In-place iterative radix-2 Cooley-Tukey FFT (Cooley & Tukey 1965), complex float.
    // Inverse = sum_k X[k] e^{+2 pi i k n / N}, NOT divided by N (Tessendorf 2001 eq. 19 sums the
    // spectrum the same way, so the caller's amplitudes are the wave amplitudes directly).
    // Forward = e^{-2 pi i k n / N}, also unscaled. n must be a power of two (>= 2).
    void FftInPlace(std::complex<float>* data, uint32_t n, bool inverse);

    // 2D transform of an n x n row-major grid (index = row * n + column): rows, then columns.
    // Rows and columns run in Common::JobSystem::ParallelFor when parallel is true; the result does not
    // depend on it (each line is transformed by the same serial code).
    void Fft2DInPlace(std::vector<std::complex<float>>& grid, uint32_t n, bool inverse, bool parallel = true);

    // O(n^4) direct inverse DFT with the same convention, for Fft2DInPlace checks (small n only).
    std::vector<std::complex<float>> DirectInverseDft2D(const std::vector<std::complex<float>>& grid, uint32_t n);
}
