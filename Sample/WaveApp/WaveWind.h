#pragma once

#include "Common/Ocean/CoastalWindField.h"
#include "Common/Ocean/GerstnerWaveSet.h"
#include "Common/Ocean/OceanSurfaceMesh.h"
#include "Common/Ocean/WindWaveSpectrum.h"
#include "WindFoliage.h"

#include <cstddef>
#include <string>
#include <vector>

namespace SasamiEngine::Sample::Wave
{
    // WaveApp's wind: one CoastalWindField drives both the wave spectrum / gust ripples and the dune grass,
    // sampled at the same time, so they stay in sync. Holds the `wave.wind` settings and the Wind section of
    // the Wave tab. WaveApp applies its amplitude / steepness scales to the waves built here and writes the
    // grass vertices.
    class WaveWind
    {
    public:
        const Common::Ocean::CoastalWindField& Field() const { return m_field; }

        void ConfigureFoliage(Common::Ocean::SeaBedFunction groundHeight, float time);
        // Bends the grass for this time (false while the grass is off).
        bool UpdateFoliage(float time);
        const Mesh& FoliageMesh() const { return m_foliage.GetMesh(); }

        // Spectrum inputs changed; the waves need BuildWaves before the next update.
        bool IsDirty() const { return m_dirty; }
        // The wind spectrum's swell + ripples, or the MakeDefault waves when wind waves are off.
        void BuildWaves(Common::Ocean::GerstnerWaveSet& waves);

        // `wave.wind` key=value pairs ("status" is skipped); "" or an ERR line.
        std::string ApplySettings(const std::vector<std::string>& args);
        std::string StatusLine(float oceanMeanGust, float foliagePushMs, size_t foliageMeshIndex, float time) const;
        void DrawUi();

    private:
        Common::Ocean::CoastalWindField m_field;
        Common::Ocean::WindWaveSpectrumSettings m_spectrumSettings;   // speed/direction are copied from m_field on rebuild
        Common::Ocean::WindWaveSpectrumInfo m_spectrumInfo;
        bool m_windWaves = true;   // swell from the wind spectrum + gust ripples; off = MakeDefault waves
        bool m_dirty = false;
        WindFoliage m_foliage;
        bool m_foliageOn = true;
        float m_foliageMs = 0.0f;  // CPU: blade bend
    };
}
