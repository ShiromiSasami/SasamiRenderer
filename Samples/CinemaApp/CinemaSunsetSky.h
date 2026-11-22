#pragma once

#include <cstdint>
#include <memory>
#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    // Stage 4d: a low-sun sky for the PV shot, baked on the CPU into an HDR equirect that replaces the
    // skybox (the ocean pass reflects the skybox cubemap, so the sea picks it up too).
    // Single scattering only (Nishita, Sirai, Tadamura & Nakamae 1993): Rayleigh + Mie + ozone absorption
    // with the Earth-like coefficients of Bruneton 2017 / Hillaire 2020. Optical depth toward the sun
    // comes from a (altitude, cos sun zenith) table, as in Bruneton & Neyret 2008's transmittance LUT.
    // Not modelled: multiple scattering (Hillaire 2020's MS LUT), so the sky is darker and more saturated
    // than a real one near the horizon; clouds; the ground below the horizon is a flat albedo.
    struct SunsetSkySettings
    {
        uint32_t width = 1024;
        uint32_t height = 512;
        float sunIrradiance = 3.0f;   // matches the directional light intensity
        float skyScale = 1.0f;        // extra multiplier on the in-scattered radiance (look tuning)
        float mieScale = 1.0f;        // multiplies the Mie (haze) density
        float sunDiscMax = 20.0f;     // cap on the sun disc radiance; the true disc would be ~1e4 x E
        float sunDiscRadius = 0.0093f; // rad; twice the real 0.27 deg, a 1024-wide texel is 0.35 deg
        float groundAlbedo = 0.1f;
        float viewerAltitude = 2.0f;  // m
        uint32_t viewSteps = 40;
        uint32_t bakeThreads = 0;       // 0 = JobSystem ParallelFor, N = N dedicated threads (background bakes)
    };

    struct SunsetSky
    {
        std::vector<float> rgb;       // width * height * 3, row 0 = zenith
        uint32_t width = 0;
        uint32_t height = 0;
        float sunTransmittance[3] = {}; // viewer -> sun through the whole atmosphere
        float maxRadiance = 0.0f;       // largest channel outside the sun disc
        float meanRadiance = 0.0f;      // solid-angle mean luminance of the upper hemisphere (disc included)
        float buildMs = 0.0f;
    };

    struct SunsetSkyOpticalDepthTable;

    // The (altitude, cos zenith) optical depth table of the atmosphere, built once and shared: the day cycle
    // reads the sun's transmittance from it every frame and passes it to BuildSunsetSky so a rebake skips
    // the table. Read-only after Build, so one instance may be used from several threads.
    class SunsetSkyAtmosphere
    {
    public:
        void Build(float mieScale);
        bool IsBuilt() const { return m_table != nullptr; }
        float MieScale() const { return m_mieScale; }
        // Transmittance from a viewer at altitudeKm toward cos zenith mu through the whole atmosphere.
        void Transmittance(float altitudeKm, float mu, float out[3]) const;
        const SunsetSkyOpticalDepthTable* Table() const { return m_table.get(); }

    private:
        std::shared_ptr<const SunsetSkyOpticalDepthTable> m_table;
        float m_mieScale = 1.0f;
    };

    // toSun: unit vector from the viewer toward the sun (world space, +y up). Direction of pixel (u, v)
    // follows the engine's equirect mapping: u = atan2(z, x) / 2pi + 0.5, v = acos(y) / pi.
    // atmosphere: reused when built with settings.mieScale, otherwise a table is built for this call.
    SunsetSky BuildSunsetSky(const SunsetSkySettings& settings, const float toSun[3],
                             const SunsetSkyAtmosphere* atmosphere = nullptr);
}
