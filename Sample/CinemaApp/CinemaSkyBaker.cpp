#include "CinemaSkyBaker.h"
#include "Application/ApplicationCore.h"

#include <algorithm>
#include <chrono>

namespace SasamiEngine::Sample::Cinema
{
    CinemaSkyBaker::~CinemaSkyBaker()
    {
        Wait();
    }

    SunsetSky CinemaSkyBaker::Bake(const SunsetSkySettings& settings, const SunsetSkyAtmosphere& atmosphere,
                                   const SkyBakeRequest& request)
    {
        const auto start = std::chrono::steady_clock::now();
        SunsetSky sky;
        if (request.sunWeight > 0.0f || request.moonWeight <= 0.0f)
        {
            SunsetSkySettings sun = settings;
            sun.sunIrradiance = settings.sunIrradiance * (std::max)(request.sunWeight, 0.0f);
            sky = BuildSunsetSky(sun, request.toSun, &atmosphere);
        }
        if (request.moonWeight > 0.0f)
        {
            SunsetSkySettings moon = settings;
            moon.sunIrradiance = request.moonWeight;
            moon.sunDiscMax = settings.sunDiscMax * request.moonWeight / (std::max)(settings.sunIrradiance, 1e-6f);
            SunsetSky moonSky = BuildSunsetSky(moon, request.toMoon, &atmosphere);
            if (sky.rgb.empty())
            {
                sky.rgb.assign(moonSky.rgb.size(), 0.0f);
                sky.width = moonSky.width;
                sky.height = moonSky.height;
            }
            for (size_t i = 0; i < sky.rgb.size(); ++i)
            {
                sky.rgb[i] += moonSky.rgb[i] * request.moonColor[i % 3];
            }
            sky.maxRadiance += moonSky.maxRadiance;
            sky.meanRadiance += moonSky.meanRadiance;
        }
        sky.buildMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
        return sky;
    }

    bool CinemaSkyBaker::Start(const SunsetSkySettings& settings, const SunsetSkyAtmosphere& atmosphere,
                               const SkyBakeRequest& request)
    {
        if (IsBusy())
        {
            return false;
        }
        if (m_thread.joinable())
        {
            m_thread.join();
        }
        m_busy.store(true, std::memory_order_release);
        SunsetSkySettings background = settings;
        background.bakeThreads = kBackgroundThreads;
        m_thread = std::thread([this, background, &atmosphere, request]() {
            SkyBakeResult result;
            result.sky = Bake(background, atmosphere, request);
            result.request = request;
            const auto iblStart = std::chrono::steady_clock::now();
            result.iblValid = Application::Runtime::ApplicationCore::GenerateHdrIblData(result.sky.rgb, result.sky.width,
                                                                  result.sky.height, result.ibl);
            result.iblMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - iblStart).count();
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_done = std::move(result);
            }
            m_busy.store(false, std::memory_order_release);
        });
        return true;
    }

    std::optional<SkyBakeResult> CinemaSkyBaker::Poll()
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        std::optional<SkyBakeResult> out = std::move(m_done);
        m_done.reset();
        return out;
    }

    void CinemaSkyBaker::Wait()
    {
        if (m_thread.joinable())
        {
            m_thread.join();
        }
        m_busy.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(m_mutex);
        m_done.reset();
    }
}
