#pragma once

#include "CinemaSunsetSky.h"
#include "Application/RenderTypes/Graphics.h"

#include <atomic>
#include <mutex>
#include <optional>
#include <thread>

namespace SasamiEngine::Sample::Cinema
{
    struct SkyBakeRequest
    {
        float toSun[3] = { 0.0f, 1.0f, 0.0f };
        float toMoon[3] = { 0.0f, -1.0f, 0.0f };
        float sunWeight = 1.0f;     // scales the sun's irradiance (0 skips the sun bake)
        float moonWeight = 0.0f;    // moon irradiance (0 skips the moon bake)
        float moonColor[3] = { 1.0f, 1.0f, 1.0f };
        float hour = 0.0f;          // only reported back
    };

    struct SkyBakeResult
    {
        SunsetSky sky;
        SkyBakeRequest request;
        // IBL of this sky, generated on the bake thread too: without it every skybox swap regenerated the
        // IBL on the frame thread (~400 ms frames, fps ~4 while the time played).
        Application::Graphics::GeneratedIblData ibl;
        bool iblValid = false;
        float iblMs = 0.0f;
    };

    // Stage TD-1: bakes a sky on a dedicated thread so the frame keeps running (the bake is ~100 ms of
    // CPU, longer than a frame). One bake at a time; Poll hands the finished sky to the main thread.
    // The sky is the sun's single scattering (BuildSunsetSky) plus, at night, the same atmosphere lit by the
    // moon (moonWeight irradiance, tinted moonColor, its disc capped in proportion); single scattering
    // is linear in the light, so the two are added. Background bakes use kBackgroundThreads threads of
    // their own instead of ParallelFor, which would take every JobSystem worker away from the frame.
    class CinemaSkyBaker
    {
    public:
        ~CinemaSkyBaker();

        // Synchronous bake on the calling thread (recording, first frame).
        static SunsetSky Bake(const SunsetSkySettings& settings, const SunsetSkyAtmosphere& atmosphere,
                              const SkyBakeRequest& request);

        // Starts a background bake; false while one is still running.
        bool Start(const SunsetSkySettings& settings, const SunsetSkyAtmosphere& atmosphere, const SkyBakeRequest& request);
        bool IsBusy() const { return m_busy.load(std::memory_order_acquire); }
        // The finished bake, once.
        std::optional<SkyBakeResult> Poll();
        // Blocks until the running bake (if any) has finished; its result is dropped.
        void Wait();

    private:
        // Threads of a background bake; the rest of the cores stay with the frame's JobSystem work.
        static constexpr uint32_t kBackgroundThreads = 4;
        std::thread m_thread;
        std::atomic<bool> m_busy{ false };
        std::mutex m_mutex;
        std::optional<SkyBakeResult> m_done;
    };
}
