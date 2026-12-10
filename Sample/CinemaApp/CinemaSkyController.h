#pragma once

#include "CinemaDayCycle.h"
#include "CinemaSkyBaker.h"
#include "CinemaSunsetSky.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Runtime
{
    class ApplicationCore;
}

namespace SasamiEngine::Sample::Cinema
{
    // CinemaApp's sky, sun and time of day: the stage 4d sunset sky baked into the skybox, the TD-1 day cycle
    // (background CPU bakes) and the TD-2.. GPU atmosphere with moon and stars. Holds the `cinema.sky` /
    // `cinema.time` commands and the Day cycle section of the Cinema tab. The star twinkle runs on the shot's
    // loop clock, so the callers pass the loop time and length.
    class CinemaSkyController
    {
    public:
        struct LoopClock
        {
            float time = 0.0f;          // seconds within [0, seconds)
            float seconds = 1.0f;
        };

        static const char* SkyUsage();
        static const char* TimeUsage();

        // The fixed sunset sun and sky, and the day cycle keyed to it.
        void Init(Application::Runtime::ApplicationCore& app);
        // Stage TD-3e: the BSC5 stars for the per-pixel night sky (Assets/Stars/BSC5, read once).
        void LoadStarCatalog(Application::Runtime::ApplicationCore& app);
        void Tick(Application::Runtime::ApplicationCore& app, float deltaTime, LoopClock clock);
        // Stage E1: an editor Play starts the day cycle at its start hour; Stop brings back the edit hour.
        void OnPlayStart();
        void OnPlayStop();
        // The background bake reads this object; join it before the renderer goes away.
        void Shutdown() { m_skyBaker.Wait(); }

        std::string SkyCommand(Application::Runtime::ApplicationCore& app, const std::vector<std::string>& args,
                               LoopClock clock);
        std::string TimeCommand(Application::Runtime::ApplicationCore& app, const std::vector<std::string>& args,
                                LoopClock clock);
        void DrawUi(Application::Runtime::ApplicationCore& app, LoopClock clock);

    private:
        void ApplySky(Application::Runtime::ApplicationCore& app);
        void TickDayCycle(Application::Runtime::ApplicationCore& app, float deltaTime, LoopClock clock);
        void ApplyDayLight(Application::Runtime::ApplicationCore& app, const DayCycleLight& light);
        void ApplyBakedSky(Application::Runtime::ApplicationCore& app, SunsetSky&& sky, float hour);
        SkyBakeRequest MakeSkyRequest(float hour) const;
        // Stage TD-2: the GPU atmosphere settings for this hour (sun + moon + stars), sent every frame.
        void ApplyGpuSky(Application::Runtime::ApplicationCore& app, float hour, LoopClock clock);
        void DisableGpuSky(Application::Runtime::ApplicationCore& app);
        void SetGpuSky(Application::Runtime::ApplicationCore& app, bool on, LoopClock clock);
        void SetDayCycle(Application::Runtime::ApplicationCore& app, bool on);

        // Stage 4d: single-scattering sunset sky baked into the skybox; the sun light colour is the same
        // atmosphere's transmittance toward the sun. Only the stats are kept, the pixels go to the renderer.
        SunsetSkySettings m_skySettings;
        float m_sunElevation = 0.16f;           // rad above the horizon (= DirectionalLight pitch)
        float m_skyTransmittance[3] = {};
        float m_skyMaxRadiance = 0.0f;
        float m_skyBuildMs = 0.0f;
        bool m_skyApplied = false;
        // Stage TD-1: time of day. Off by default (the fixed sunset above). While on, the light, exposure
        // and sky follow m_hour; the sky is re-baked in the background whenever the sun has moved.
        SunsetSkyAtmosphere m_atmosphere;
        CinemaDayCycle m_dayCycle;
        bool m_dayCycleOn = false;
        bool m_timePlaying = false;
        float m_hour = 17.6f;
        float m_dayStartHour = 6.0f;       // where an editor Play starts the day cycle (cinema.time start=)
        float m_editHour = 17.6f;          // Stage E1: the edit hour, kept while an editor Play runs
        float m_skyHour = -100.0f;         // hour of the sky currently in the skybox
        float m_skyMean = 0.0f;            // its mean luminance (exposure input)
        float m_skyApplyMs = 0.0f;         // CPU time of the last skybox swap (upload + refresh)
        float m_skyIblMs = 0.0f;           // background IBL generation of the last swapped sky
        float m_skyBakeLatencyMs = 100.0f; // wall time of the last background bake (prediction)
        uint32_t m_skySwaps = 0;
        CinemaSkyBaker m_skyBaker;         // after m_atmosphere: destroyed (joined) first
        // Stage TD-2: while the day cycle runs, the sky is the renderer's GPU atmosphere (re-rendered every frame,
        // no bake, no swap); false = the TD-1 background CPU bakes. The exposure needs a sky mean: since TD-3 it is
        // read back from the GPU sky cube (AtmosphereSkyStats::meanLuminance, a few frames old). m_gpuSkyMeanCpu
        // (cinema.sky mean cpu) brings back the 64x32 CPU single-scattering bake every kGpuSkyMeanHours, which
        // lacks the GPU's multiple scattering and reads darker; it also fills in until the first readback.
        bool m_gpuSky = true;
        bool m_gpuSkyMeanCpu = false;
        float m_starBrightness = 0.6f;
        uint32_t m_iblFacesPerFrame = 6;   // TD-3c: IBL convolution time slice (cinema.sky iblfaces=N)
        float m_starTwinkle = 0.15f;       // TD-3b: scintillation sigma at the zenith (cinema.sky twinkle=)
        // TD-4a: per-pixel moon (cinema.sky moon ...): lit sphere with maria instead of a glowing disc in the cube.
        bool m_moonPerPixel = true;
        // rad: 2.2 deg across, ~4x the real 0.52 deg (a telephoto-sized moon for the shot; at the real size it
        // reads as a dot in the wide CinemaApp view).
        float m_moonRadius = 0.0192f;
        float m_moonRadiance = 2.0f;
        // TD-3e: BSC5 catalogue stars instead of the hashed field (cinema.sky catalog 0|1).
        bool m_starCatalog = true;
        bool m_starCatalogLoaded = false;
        std::string m_starCatalogInfo = "not loaded";
        float m_gpuSkyMeanHour = -100.0f;
        float m_cpuSkyMean = 0.0f;         // last CPU 64x32 bake mean (A/B and fallback)
    };
}
