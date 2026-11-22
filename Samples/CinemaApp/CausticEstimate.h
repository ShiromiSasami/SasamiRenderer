#pragma once

#include <cstdint>
#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    // Stage 4e: CPU twin of OceanSurface_PS's caustic term over one tile of the ripple slope field, for
    // `cinema.caustic check`. Curvature by the same one-texel central differences, J = I + k H with
    // k = depth * (1 - 1/1.33). On a periodic grid sum(D_x a * D_z b) = sum(D_z a * D_x b) and the mean of a
    // difference is 0, so mean(det J) is 1 up to rounding: a check of the difference stencils (it does not
    // catch a transposed H, whose determinant is the same).
    struct CausticEstimate
    {
        double meanDetJ = 0.0;
        float pastFocus = 0.0f;   // fraction of texels with det J <= 0
        float meanGain = 0.0f;    // mean of min(1/|det J|, maxGain)
        float p99Gain = 0.0f;     // 99th percentile of the unclamped 1/|det J|
    };

    CausticEstimate EstimateCaustics(const std::vector<float>& slopes, uint32_t resolution, float patchSize,
                                     float depth, float maxGain);
}
