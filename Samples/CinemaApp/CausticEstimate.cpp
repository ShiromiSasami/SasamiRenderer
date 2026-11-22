#include "CausticEstimate.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::Sample::Cinema
{
    CausticEstimate EstimateCaustics(const std::vector<float>& slopes, uint32_t resolution, float patchSize,
                                     float depth, float maxGain)
    {
        CausticEstimate result;
        const uint32_t n = resolution;
        if (n < 2 || slopes.size() < size_t(n) * n * 2)
        {
            return result;
        }
        const float texel = patchSize / float(n);
        const float k = depth * (1.0f - 1.0f / 1.33f);
        auto at = [&](uint32_t iz, uint32_t ix, uint32_t c) { return slopes[(size_t(iz % n) * n + (ix % n)) * 2 + c]; };

        std::vector<float> gains;
        gains.reserve(size_t(n) * n);
        double sumDet = 0.0;
        double sumGain = 0.0;
        uint32_t past = 0;
        for (uint32_t iz = 0; iz < n; ++iz)
        {
            for (uint32_t ix = 0; ix < n; ++ix)
            {
                const float hxx = (at(iz, ix + 1, 0) - at(iz, ix + n - 1, 0)) / (2.0f * texel);
                const float hxz = (at(iz + 1, ix, 0) - at(iz + n - 1, ix, 0)) / (2.0f * texel);
                const float hzx = (at(iz, ix + 1, 1) - at(iz, ix + n - 1, 1)) / (2.0f * texel);
                const float hzz = (at(iz + 1, ix, 1) - at(iz + n - 1, ix, 1)) / (2.0f * texel);
                const float det = (1.0f + k * hxx) * (1.0f + k * hzz) - k * k * hxz * hzx;
                sumDet += det;
                if (det <= 0.0f)
                {
                    ++past;
                }
                const float gain = 1.0f / (std::max)(std::fabs(det), 1e-4f);
                gains.push_back(gain);
                sumGain += (std::min)(gain, maxGain);
            }
        }
        const double count = double(n) * n;
        result.meanDetJ = sumDet / count;
        result.pastFocus = float(past / count);
        result.meanGain = float(sumGain / count);
        const size_t p99 = std::min(gains.size() - 1, size_t(0.99 * double(gains.size())));
        std::nth_element(gains.begin(), gains.begin() + p99, gains.end());
        result.p99Gain = gains[p99];
        return result;
    }
}
