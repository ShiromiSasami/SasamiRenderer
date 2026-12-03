#include "RadixTwoFft.h"

#include "Common/Jobs/ParallelFor.h"

#include <cmath>
#include <utility>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr double TWO_PI = 6.283185307179586476925286766559;

        void TransformLine(std::complex<float>* data, uint32_t n, bool inverse)
        {
            FftInPlace(data, n, inverse);
        }
    }

    void FftInPlace(std::complex<float>* data, uint32_t n, bool inverse)
    {
        // Bit-reversal permutation.
        for (uint32_t i = 1, j = 0; i < n; ++i)
        {
            uint32_t bit = n >> 1;
            for (; j & bit; bit >>= 1)
            {
                j ^= bit;
            }
            j ^= bit;
            if (i < j)
            {
                std::swap(data[i], data[j]);
            }
        }

        const double sign = inverse ? 1.0 : -1.0;
        for (uint32_t len = 2; len <= n; len <<= 1)
        {
            // Twiddles of this stage from a double angle, so float rounding does not accumulate.
            const uint32_t half = len >> 1;
            for (uint32_t start = 0; start < n; start += len)
            {
                for (uint32_t k = 0; k < half; ++k)
                {
                    const double angle = sign * TWO_PI * static_cast<double>(k) / static_cast<double>(len);
                    const std::complex<float> w(static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle)));
                    const std::complex<float> u = data[start + k];
                    const std::complex<float> v = data[start + k + half] * w;
                    data[start + k] = u + v;
                    data[start + k + half] = u - v;
                }
            }
        }
    }

    void Fft2DInPlace(std::vector<std::complex<float>>& grid, uint32_t n, bool inverse, bool parallel)
    {
        std::complex<float>* base = grid.data();
        auto rowPass = [base, n, inverse](uint32_t row)
        {
            TransformLine(base + static_cast<size_t>(row) * n, n, inverse);
        };
        auto columnPass = [base, n, inverse](uint32_t column)
        {
            std::vector<std::complex<float>> line(n);
            for (uint32_t r = 0; r < n; ++r)
            {
                line[r] = base[static_cast<size_t>(r) * n + column];
            }
            TransformLine(line.data(), n, inverse);
            for (uint32_t r = 0; r < n; ++r)
            {
                base[static_cast<size_t>(r) * n + column] = line[r];
            }
        };

        if (parallel)
        {
            Common::JobSystem::ParallelFor(n, [&](uint32_t i) { rowPass(i); });
            Common::JobSystem::ParallelFor(n, [&](uint32_t i) { columnPass(i); });
        }
        else
        {
            for (uint32_t i = 0; i < n; ++i)
            {
                rowPass(i);
            }
            for (uint32_t i = 0; i < n; ++i)
            {
                columnPass(i);
            }
        }
    }

    std::vector<std::complex<float>> DirectInverseDft2D(const std::vector<std::complex<float>>& grid, uint32_t n)
    {
        std::vector<std::complex<float>> out(static_cast<size_t>(n) * n);
        for (uint32_t r = 0; r < n; ++r)
        {
            for (uint32_t c = 0; c < n; ++c)
            {
                std::complex<double> sum(0.0, 0.0);
                for (uint32_t kr = 0; kr < n; ++kr)
                {
                    for (uint32_t kc = 0; kc < n; ++kc)
                    {
                        const double angle = TWO_PI * static_cast<double>(kr * r + kc * c) / static_cast<double>(n);
                        const std::complex<float> in = grid[static_cast<size_t>(kr) * n + kc];
                        sum += std::complex<double>(in.real(), in.imag()) * std::complex<double>(std::cos(angle), std::sin(angle));
                    }
                }
                out[static_cast<size_t>(r) * n + c] = std::complex<float>(static_cast<float>(sum.real()), static_cast<float>(sum.imag()));
            }
        }
        return out;
    }
}
