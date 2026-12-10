#pragma once

// Renderer ocean types re-exported for Sample code (see Graphics.h).
#include "Renderer/Ocean/CoastalWindField.h"
#include "Renderer/Ocean/GerstnerWaveSet.h"
#include "Renderer/Ocean/OceanSurfaceMesh.h"
#include "Renderer/Ocean/WindWaveSpectrum.h"

namespace SasamiEngine::inline Application::Ocean
{
    using Renderer::Ocean::BuildWindWaves;
    using Renderer::Ocean::CoastalWindField;
    using Renderer::Ocean::CoastalWindSample;
    using Renderer::Ocean::CoastalWindSettings;
    using Renderer::Ocean::GerstnerSample;
    using Renderer::Ocean::GerstnerWave;
    using Renderer::Ocean::GerstnerWaveSet;
    using Renderer::Ocean::OceanSurfaceMesh;
    using Renderer::Ocean::OceanSurfaceSettings;
    using Renderer::Ocean::OceanSurfaceStats;
    using Renderer::Ocean::RunCoastalWindSelfTest;
    using Renderer::Ocean::RunGerstnerSelfTest;
    using Renderer::Ocean::RunWindWaveSpectrumSelfTest;
    using Renderer::Ocean::SeaBedFunction;
    using Renderer::Ocean::WindWaveSpectrumInfo;
    using Renderer::Ocean::WindWaveSpectrumSettings;
}
