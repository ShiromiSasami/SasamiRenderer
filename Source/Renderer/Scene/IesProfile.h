#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Scene
{
    // IES LM-63 photometric profile (task 20261030-todo045 P10), resampled to the grid IesProfileScale in
    // PBR_DirectLighting.hlsli reads: kVerticalSamples vertical angles 0..180 deg (0 = nadir, the photometric
    // axis) by kHorizontalSamples horizontal angles 0..360 deg (wrapping), values[h * kVerticalSamples + v]
    // = candela / peak candela. Only type C photometry (the common one for luminaires) is accepted.
    struct IesProfile
    {
        static constexpr uint32_t kVerticalSamples = 64u;   // IES_VERTICAL
        static constexpr uint32_t kHorizontalSamples = 32u; // IES_HORIZONTAL
        static constexpr uint32_t kValueCount = kVerticalSamples * kHorizontalSamples;

        std::vector<float> values;
        float peakCandela = 0.0f;   // after the file's candela multiplier
        uint32_t verticalAngles = 0;
        uint32_t horizontalAngles = 0;
    };

    // Parses the text of an .ies file. Returns false with a one-line reason in error.
    bool ParseIesProfile(const std::string& text, IesProfile& out, std::string& error);
}
