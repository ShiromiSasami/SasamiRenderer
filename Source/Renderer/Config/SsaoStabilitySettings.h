#pragma once

#include <cstdint>

namespace SasamiEngine::Render
{
    // SSAO stability options (2026-10-30, Discord: far-field AO "boils" when the camera moves). Every default
    // reproduces the old SSAO bit for bit; each option can be switched on its own to compare.

    // How SSAO_PS rotates its sample kernel per pixel.
    enum class SsaoNoiseMode : uint32_t
    {
        WhiteHash = 0,            // old: sin-hash of the pixel position, no structure, survives any blur as grain
        Tiled4x4 = 1,             // 4x4 interleaved (Bayer order) rotations, the classic SSAO noise tile that a 4x4
                                  // blur cancels exactly (Crytek 2007 / Bavoil & Sainz 2008 style)
        InterleavedGradient = 2,  // Jimenez 2014 IGN, low-discrepancy in screen space
    };

    // How SSAO_Blur_PS filters the raw AO.
    enum class SsaoBlurMode : uint32_t
    {
        NdcGaussian5 = 0,     // old: 5x5 binomial, depth weight exp(-32 |dz|) on reverse-Z NDC depth (vanishes far away)
        LinearGaussian5 = 1,  // 5x5 binomial, relative linear view-depth weight
        LinearBox4 = 2,       // 4x4 box (matches the Tiled4x4 noise period), relative linear view-depth weight
    };

    struct SsaoStabilitySettings
    {
        SsaoNoiseMode noise = SsaoNoiseMode::WhiteHash;
        SsaoBlurMode blur = SsaoBlurMode::NdcGaussian5;
        float blurDepthTolerance = 0.02f;   // linear blur modes: |dz| / z that halves (e^-1) a tap's weight
        float minRadiusPixels = 0.0f;       // 0 = off; else the world radius grows so it spans at least this many pixels

        // Temporal accumulation (SSAOTemporalRenderPass): reproject last frame's AO through the camera motion
        // (static scene assumed, no motion vectors), reject by distance-to-camera, clamp to the 3x3 neighbourhood
        // of this frame's raw AO, blend by `temporalAlpha`. While on, the noise rotation changes every frame.
        bool temporal = false;
        float temporalAlpha = 0.1f;            // weight of the current frame
        float temporalDepthTolerance = 0.05f;  // relative distance mismatch that rejects a history tap
        bool temporalClamp = true;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Render; }
