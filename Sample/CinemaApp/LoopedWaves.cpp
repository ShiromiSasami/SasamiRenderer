#include "LoopedWaves.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::Sample::Cinema
{
    std::vector<Common::Ocean::GerstnerWave> QuantizeWavesToLoop(const std::vector<Common::Ocean::GerstnerWave>& waves, float loopSeconds)
    {
        std::vector<Common::Ocean::GerstnerWave> out = waves;
        if (loopSeconds <= 0.0f) {
            return out;
        }
        constexpr float TWO_PI = 6.28318530718f;
        constexpr float g = Common::Ocean::GerstnerWaveSet::GRAVITY;
        const float base = TWO_PI / loopSeconds;
        for (Common::Ocean::GerstnerWave& wave : out) {
            const float k = TWO_PI / wave.wavelength;
            const float omega = std::sqrt(g * k);
            const long n = (std::max)(1L, std::lround(omega / base));
            const float omegaQ = static_cast<float>(n) * base;
            wave.wavelength = TWO_PI * g / (omegaQ * omegaQ);
            wave.gustResponse = 0.0f;
        }
        return out;
    }

    float MeasureLoopHeightError(const Common::Ocean::GerstnerWaveSet& waves, float loopSeconds)
    {
        if (loopSeconds <= 0.0f) {
            return 0.0f;
        }
        const float xs[] = { -20.0f, 0.0f, 15.0f };
        const float zs[] = { -10.0f, 0.0f, 10.0f };
        const float ts[] = { 0.0f, 3.7f };
        float maxError = 0.0f;
        for (float x : xs) {
            for (float z : zs) {
                for (float t : ts) {
                    const float a = waves.Evaluate(x, z, t, 1.0f).position[1];
                    const float b = waves.Evaluate(x, z, t + loopSeconds, 1.0f).position[1];
                    maxError = (std::max)(maxError, std::fabs(a - b));
                }
            }
        }
        return maxError;
    }
}
