#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Settings
{
    // Denoiser for the SWRT ambient occlusion (SwrtAoDenoiser): temporal accumulation with
    // depth/normal-validated reprojection, then edge-aware a-trous iterations. enabled = false is the
    // old raw per-frame AO, unchanged.
    struct SwrtAoDenoiseSettings
    {
        bool     enabled = true;
        float    maxHistory = 16.0f;      // alpha floor = 1 / maxHistory
        uint32_t blurIterations = 2u;     // 0..3 (step widths 1, 2, 4)
        float    depthTolerance = 0.03f;  // reprojection: |d_hist - d_expected| <= d * tol
        float    normalThreshold = 0.9f;  // reprojection: dot(N, N_hist) >= threshold
        float    planeTolerance = 0.02f;  // blur: depth difference relative to the centre distance
        bool     showHistoryLength = false; // debug: AO = history length / 16
    };
}

namespace SasamiEngine { using namespace Renderer::Settings; }
namespace SasamiEngine::inline Renderer { using namespace Settings; }
