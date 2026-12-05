#pragma once

#include "Application/RenderTypes/Ocean.h"

#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    // Makes a deep-water wave set repeat exactly every `loopSeconds` (Tessendorf 2001, "Simulating
    // Ocean Water", section on looping in time: quantise each frequency to a multiple of 2 pi / T).
    // GerstnerWaveSet derives omega from the wavelength (omega = sqrt(g k)), so each wave keeps its
    // amplitude/direction/steepness and gets the wavelength whose omega is the nearest non-zero
    // multiple n * 2 pi / T: lambda = 2 pi g / omega^2. gustResponse is cleared, because the wind gust
    // field is not periodic. loopSeconds <= 0 returns the waves unchanged.
    std::vector<Application::Ocean::GerstnerWave> QuantizeWavesToLoop(const std::vector<Application::Ocean::GerstnerWave>& waves, float loopSeconds);

    // Largest |height(t) - height(t + loopSeconds)| over a few sample points; ~0 when the set loops.
    float MeasureLoopHeightError(const Application::Ocean::GerstnerWaveSet& waves, float loopSeconds);
}
