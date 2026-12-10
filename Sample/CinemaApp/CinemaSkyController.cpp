#include "CinemaSkyController.h"

#include "ApplicationCore.h"
#include "ApplicationResourcePaths.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Debug/FrameRecorder.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Tools/AppTools.h"
#include "Application/UI/UIParts.h"
#include "CinemaShot.h"
#include "Application/RenderTypes/Graphics.h"
import Sasami.Common;
#include "imgui.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr const char* kTimeUsage =
            "cinema.time on|off|play|pause|status | [hour=H] [start=H] [period=S] [adapt=K] [moon=I] [maxexp=E] [ambient=0|1] [noon=RAD]";
        constexpr const char* kSkyUsage =
            "cinema.sky status | gpu 0|1 | stars=K | moon 0|1|[phase=DEG size=DEG radiance=L] | twinkle=S | iblfaces=N | catalog 0|1|status|selftest | mean gpu|cpu | regen [elev=RAD] [mie=K] [scale=K] [disc=MAX]";
        // Sky re-bake threshold: the sun moves 15 deg per hour, so 0.04 h is 0.6 deg.
        constexpr float kSkyRebakeHours = 0.04f;
        // GPU sky: the exposure's sky mean is re-estimated on the CPU after the sun moved this much (0.3 deg).
        constexpr float kGpuSkyMeanHours = 0.02f;
        constexpr float kPi = 3.14159265358979f;

        double NowMs()
        {
            using Clock = std::chrono::steady_clock;
            return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        }
    }

    const char* CinemaSkyController::SkyUsage()
    {
        return kSkyUsage;
    }

    const char* CinemaSkyController::TimeUsage()
    {
        return kTimeUsage;
    }

    void CinemaSkyController::Init(ApplicationCore& app)
    {
        app.SetDirectionalLight(MakeCinemaSunLight());
        m_sunElevation = MakeCinemaSunLight().pitch;
        m_atmosphere.Build(m_skySettings.mieScale);
        DayCycleSettings day;
        day.referenceElevation = m_sunElevation;
        day.sunIrradiance = MakeCinemaSunLight().intensity;
        day.baseExposure = app.GetExposure();
        day.skyAmbient = app.GetSkyAmbientIntensity();
        m_dayCycle.Configure(day, &m_atmosphere);
        m_hour = m_dayCycle.EveningHourAtElevation(m_sunElevation);
        ApplySky(app);
    }

    void CinemaSkyController::LoadStarCatalog(ApplicationCore& app)
    {
        m_starCatalogLoaded = false;
        const std::string path = ApplicationResourcePaths::ResolveAssetPathString("Stars/BSC5");
        std::ifstream file(path, std::ios::binary);
        if (!file)
        {
            m_starCatalogInfo = "missing " + path;
            return;
        }
        const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        std::vector<float> packed;
        BrightStarCatalogStats stats;
        std::string error;
        if (!BuildBrightStarGrid(bytes, packed, stats, error))
        {
            m_starCatalogInfo = "parse failed: " + error;
            return;
        }
        if (!app.SetSkyStarCatalog(packed))
        {
            m_starCatalogInfo = "upload failed";
            return;
        }
        char text[160];
        std::snprintf(text, sizeof(text), "entries=%u stars=%u skipped=%u maxPerCell=%u brightest=%.2f kb=%zu",
                      stats.entries, stats.stars, stats.skipped, stats.maxPerCell, stats.brightestMagnitude,
                      packed.size() * sizeof(float) / 1024);
        m_starCatalogInfo = text;
        m_starCatalogLoaded = true;
    }

    void CinemaSkyController::Tick(ApplicationCore& app, float deltaTime, LoopClock clock)
    {
        TickDayCycle(app, deltaTime, clock);
    }

    void CinemaSkyController::OnPlayStart()
    {
        m_editHour = m_hour;
        if (m_dayCycleOn)
        {
            m_hour = m_dayStartHour;
        }
    }

    void CinemaSkyController::OnPlayStop()
    {
        m_hour = m_editHour;
    }

    void CinemaSkyController::ApplySky(ApplicationCore& app)
    {
        DirectionalLight sun = app.GetDirectionalLight();
        sun.pitch = m_sunElevation;
        float lightDir[3];
        Math::DirectionFromYawPitch(sun.yaw, sun.pitch, lightDir);
        const float toSun[3] = { -lightDir[0], -lightDir[1], -lightDir[2] };
        SunsetSky sky = BuildSunsetSky(m_skySettings, toSun, &m_atmosphere);
        if (std::fabs(m_sunElevation - m_dayCycle.Settings().referenceElevation) < 1e-6f)
        {
            m_dayCycle.SetReferenceSkyMean(sky.meanRadiance);
        }
        m_skyMean = sky.meanRadiance;
        std::copy(sky.sunTransmittance, sky.sunTransmittance + 3, m_skyTransmittance);
        m_skyMaxRadiance = sky.maxRadiance;
        m_skyBuildMs = sky.buildMs;

        // The sun keeps its intensity; only its hue follows the atmosphere so sky and light agree.
        const float peak = (std::max)(1e-6f, (std::max)(m_skyTransmittance[0], (std::max)(m_skyTransmittance[1], m_skyTransmittance[2])));
        sun.color.r = m_skyTransmittance[0] / peak;
        sun.color.g = m_skyTransmittance[1] / peak;
        sun.color.b = m_skyTransmittance[2] / peak;
        app.SetDirectionalLight(sun);

        const uint32_t width = sky.width;
        const uint32_t height = sky.height;
        app.SetSkyboxHdrEquirectData(std::move(sky.rgb), width, height);
        app.SetSkyboxLoadFormat(ApplicationCore::SkyboxLoadFormat::HdrEquirect);
        app.RefreshEnvironmentAssets();
        m_skyApplied = true;
    }

    std::string CinemaSkyController::SkyCommand(ApplicationCore& app, const std::vector<std::string>& args, LoopClock clock)
    {
        if (!args.empty() && args[0] == "regen")
        {
            std::vector<std::string> options(args.begin() + 1, args.end());
            std::map<std::string, std::string> values;
            if (!Debug::ParseKeyValues(options, { "elev", "mie", "scale", "disc" }, values))
            {
                return std::string("ERR usage: ") + kSkyUsage;
            }
            const std::pair<const char*, float*> keys[] = {
                { "elev", &m_sunElevation }, { "mie", &m_skySettings.mieScale },
                { "scale", &m_skySettings.skyScale }, { "disc", &m_skySettings.sunDiscMax },
            };
            for (const auto& [key, target] : keys)
            {
                const auto it = values.find(key);
                if (it == values.end())
                {
                    continue;
                }
                const std::optional<float> parsed = Debug::ParseFloat(it->second);
                if (!parsed || (std::string(key) != "elev" && *parsed < 0.0f))
                {
                    return std::string("ERR bad ") + key;
                }
                *target = *parsed;
            }
            if (m_skySettings.mieScale != m_atmosphere.MieScale())
            {
                // The background bake reads the table; finish it before replacing the table.
                m_skyBaker.Wait();
                m_atmosphere.Build(m_skySettings.mieScale);
                m_dayCycle.Configure(m_dayCycle.Settings(), &m_atmosphere);
            }
            if (m_dayCycleOn)
            {
                return "ERR the day cycle owns the sun (cinema.time off first)";
            }
            if (m_gpuSky && m_atmosphere.MieScale() != m_skySettings.mieScale)
            {
                m_gpuSkyMeanHour = -100.0f;
            }
            ApplySky(app);
        }
        else if (args.size() == 2 && args[0] == "gpu" && (args[1] == "0" || args[1] == "1"))
        {
            SetGpuSky(app, args[1] == "1", clock);
        }
        else if (args.size() == 2 && args[0] == "catalog")
        {
            if (args[1] == "selftest")
            {
                std::string failed;
                const int passed = RunBrightStarCatalogSelfTest(failed);
                return std::string(failed.empty() ? "OK" : "ERR") + " checks=" + std::to_string(passed) +
                       " failed=" + (failed.empty() ? "none" : failed);
            }
            if (args[1] == "status")
            {
                return std::string("OK catalog=") + (m_starCatalog ? "1" : "0") + " loaded=" +
                       (m_starCatalogLoaded ? "1 " : "0 ") + m_starCatalogInfo;
            }
            if (args[1] != "0" && args[1] != "1")
            {
                return "ERR usage: cinema.sky catalog 0|1|status|selftest";
            }
            m_starCatalog = args[1] == "1";
        }
        else if (args.size() == 1 && args[0].rfind("iblfaces=", 0) == 0)
        {
            const std::optional<int> v = Debug::ParseInt(args[0].substr(9));
            if (!v || *v < 1 || *v > 6)
            {
                return "ERR iblfaces is 1..6";
            }
            m_iblFacesPerFrame = uint32_t(*v);
        }
        else if (!args.empty() && args[0] == "moon")
        {
            if (args.size() == 2 && (args[1] == "0" || args[1] == "1"))
            {
                m_moonPerPixel = args[1] == "1";
            }
            else
            {
                std::map<std::string, std::string> values;
                const std::vector<std::string> options(args.begin() + 1, args.end());
                if (!Debug::ParseKeyValues(options, { "phase", "size", "radiance" }, values))
                {
                    return "ERR usage: cinema.sky moon 0|1 | [phase=DEG] [size=DEG] [radiance=L]";
                }
                for (const auto& [key, text] : values)
                {
                    const std::optional<float> v = Debug::ParseFloat(text);
                    if (!v || *v < 0.0f)
                    {
                        return "ERR bad " + key;
                    }
                    if (key == "phase")
                    {
                        m_dayCycle.SetMoonPhase((std::min)(*v, 180.0f) * kPi / 180.0f);
                    }
                    else if (key == "size")
                    {
                        m_moonRadius = 0.5f * *v * kPi / 180.0f;
                    }
                    else
                    {
                        m_moonRadiance = *v;
                    }
                }
            }
            char moonText[160];
            std::snprintf(moonText, sizeof(moonText), "OK moon=%d phase=%.1f size=%.2f radiance=%.2f",
                m_moonPerPixel ? 1 : 0, m_dayCycle.Settings().moonPhase * 180.0f / kPi, 2.0f * m_moonRadius * 180.0f / kPi,
                m_moonRadiance);
            return moonText;
        }
        else if (args.size() == 1 && args[0].rfind("twinkle=", 0) == 0)
        {
            const std::optional<float> v = Debug::ParseFloat(args[0].substr(8));
            if (!v || *v < 0.0f)
            {
                return "ERR bad twinkle";
            }
            m_starTwinkle = *v;
        }
        else if (args.size() == 2 && args[0] == "mean" && (args[1] == "gpu" || args[1] == "cpu"))
        {
            m_gpuSkyMeanCpu = args[1] == "cpu";
            m_gpuSkyMeanHour = -100.0f;
        }
        else if (args.size() == 1 && args[0].rfind("stars=", 0) == 0)
        {
            const std::optional<float> v = Debug::ParseFloat(args[0].substr(6));
            if (!v || *v < 0.0f)
            {
                return "ERR bad stars";
            }
            m_starBrightness = *v;
        }
        else if (!args.empty() && args[0] != "status")
        {
            return std::string("ERR usage: ") + kSkyUsage;
        }
        const DirectionalLight sun = app.GetDirectionalLight();
        const AtmosphereSkyStats gpuStats = app.GetAtmosphereSkyStats();
        char gpuText[300];
        std::snprintf(gpuText, sizeof(gpuText),
            " gpu=%d gpuActive=%d gpuFrames=%u lutBuilds=%u skyFace=%u stars=%.2f twinkle=%.2f skyMean=%.4f mean=%s gpuMean=%s%.4f cpuMean=%.4f iblFaces=%u catalog=%d",
            m_gpuSky ? 1 : 0, gpuStats.active ? 1 : 0, unsigned(gpuStats.recordedFrames), unsigned(gpuStats.lutBuilds),
            unsigned(gpuStats.skyFaceSize), m_starBrightness, m_starTwinkle, m_skyMean, m_gpuSkyMeanCpu ? "cpu" : "gpu",
            gpuStats.meanValid ? "" : "(none)", gpuStats.meanLuminance, m_cpuSkyMean, unsigned(gpuStats.iblFacesPerFrame), gpuStats.starCatalogActive ? 1 : 0);
        char buffer[520];
        std::snprintf(buffer, sizeof(buffer),
            "OK applied=%d elev=%.3f mie=%.2f scale=%.2f disc=%.1f size=%ux%u buildMs=%.0f maxRadiance=%.3f sunT=%.3f,%.3f,%.3f sunColor=%.3f,%.3f,%.3f",
            m_skyApplied ? 1 : 0, m_sunElevation, m_skySettings.mieScale, m_skySettings.skyScale, m_skySettings.sunDiscMax,
            m_skySettings.width, m_skySettings.height, m_skyBuildMs, m_skyMaxRadiance,
            m_skyTransmittance[0], m_skyTransmittance[1], m_skyTransmittance[2], sun.color.r, sun.color.g, sun.color.b);
        return std::string(buffer) + gpuText;
    }

    SkyBakeRequest CinemaSkyController::MakeSkyRequest(float hour) const
    {
        const DayCycleLight light = m_dayCycle.Evaluate(hour);
        SkyBakeRequest request;
        std::copy(light.toSun, light.toSun + 3, request.toSun);
        std::copy(light.toMoon, light.toMoon + 3, request.toMoon);
        // The sky depends only on where the sun is, not on the light's fade: just after sunset the upper
        // air is still sunlit (twilight). Far below the horizon nothing is left, so the bake is skipped.
        request.sunWeight = light.sunElevation > -0.35f ? 1.0f : 0.0f;
        request.moonWeight = light.moonWeight;
        std::copy(m_dayCycle.Settings().moonColor, m_dayCycle.Settings().moonColor + 3, request.moonColor);
        request.hour = hour;
        return request;
    }

    void CinemaSkyController::ApplyDayLight(ApplicationCore& app, const DayCycleLight& light)
    {
        DirectionalLight sun = app.GetDirectionalLight();
        sun.yaw = light.yaw;
        sun.pitch = light.pitch;
        sun.color.r = light.color[0];
        sun.color.g = light.color[1];
        sun.color.b = light.color[2];
        sun.intensity = light.intensity;
        app.SetDirectionalLight(sun);
        m_sunElevation = light.sunElevation;
        app.SetExposure(m_dayCycle.Exposure(light, m_skyMean));
        if (m_dayCycle.Settings().ambientFollowsSky)
        {
            app.SetSkyAmbientIntensity(m_dayCycle.SkyAmbient(m_skyMean));
        }
    }

    void CinemaSkyController::ApplyGpuSky(ApplicationCore& app, float hour, LoopClock clock)
    {
        const DayCycleLight light = m_dayCycle.Evaluate(hour);
        const SkyBakeRequest request = MakeSkyRequest(hour);
        AtmosphereSkySettings gpu;
        gpu.enabled = true;
        std::copy(light.toSun, light.toSun + 3, gpu.toSun);
        std::copy(light.toMoon, light.toMoon + 3, gpu.toMoon);
        for (int c = 0; c < 3; ++c)
        {
            // Same units as the CPU bake: radiance per unit irradiance times the irradiance at the top.
            gpu.sunIlluminance[c] = m_skySettings.sunIrradiance;
            gpu.moonIlluminance[c] = request.moonWeight * request.moonColor[c];
        }
        gpu.mieScale = m_skySettings.mieScale;
        gpu.skyScale = m_skySettings.skyScale;
        gpu.groundAlbedo = m_skySettings.groundAlbedo;
        gpu.viewerAltitude = m_skySettings.viewerAltitude;
        gpu.discRadius = m_skySettings.sunDiscRadius;
        gpu.discMaxPerIlluminance = m_skySettings.sunDiscMax / (std::max)(m_skySettings.sunIrradiance, 1e-6f);
        // Stars come out as the sun goes below -2 deg and are full from -11 deg (nautical twilight, roughly).
        const float f = std::clamp((-light.sunElevation - 0.035f) / 0.16f, 0.0f, 1.0f);
        gpu.starIntensity = m_starBrightness * f * f * (3.0f - 2.0f * f);
        // The sun's own diurnal circle (CinemaDayCycle::SunDirection): x -> (0, cos tilt, sin tilt) about this
        // axis by the hour angle, so the stars turn with the sun and the moon.
        const float tilt = 0.5f * kPi - m_dayCycle.Settings().maxElevation;
        gpu.starAxis[0] = 0.0f;
        gpu.starAxis[1] = -std::sin(tilt);
        gpu.starAxis[2] = std::cos(tilt);
        gpu.starRotation = (hour - 6.0f) / 24.0f * 2.0f * kPi;
        // TD-3b: twinkle on the wave loop's clock, so a recorded loop repeats.
        gpu.starTwinkle = m_starTwinkle;
        gpu.moonPerPixel = m_moonPerPixel;
        gpu.moonDiscRadius = m_moonRadius;
        gpu.moonDiscRadiance = m_moonRadiance;
        gpu.iblFacesPerFrame = m_iblFacesPerFrame;
        gpu.starCatalog = m_starCatalog && m_starCatalogLoaded;
        gpu.starTime = clock.time;
        gpu.starTwinklePeriod = clock.seconds;
        app.SetAtmosphereSky(gpu);

        const auto hourGap = [](float a, float b)
        {
            const float d = std::fmod(std::fabs(a - b), 24.0f);
            return (std::min)(d, 24.0f - d);
        };
        // TD-3: the GPU cube's own mean (a few frames old); the CPU bake only for the A/B or until the first readback.
        const AtmosphereSkyStats gpuStats = app.GetAtmosphereSkyStats();
        const bool useGpuMean = !m_gpuSkyMeanCpu && gpuStats.meanValid;
        if (!useGpuMean && (hourGap(hour, m_gpuSkyMeanHour) > kGpuSkyMeanHours || m_gpuSkyMeanHour < 0.0f))
        {
            SunsetSkySettings meanSky = m_skySettings;
            meanSky.width = 64;
            meanSky.height = 32;
            meanSky.viewSteps = 16;
            meanSky.bakeThreads = 0;
            m_cpuSkyMean = CinemaSkyBaker::Bake(meanSky, m_atmosphere, request).meanRadiance;
            m_gpuSkyMeanHour = hour;
        }
        m_skyMean = useGpuMean ? gpuStats.meanLuminance : m_cpuSkyMean;
        m_skyHour = hour;
        m_skyApplied = true;
    }

    void CinemaSkyController::SetGpuSky(ApplicationCore& app, bool on, LoopClock clock)
    {
        if (on == m_gpuSky)
        {
            return;
        }
        m_gpuSky = on;
        m_skyBaker.Wait();
        if (!on)
        {
            DisableGpuSky(app);
            if (!m_dayCycleOn)
            {
                ApplySky(app);
            }
        }
        if (m_dayCycleOn)
        {
            TickDayCycle(app, 0.0f, clock);
        }
    }

    void CinemaSkyController::DisableGpuSky(ApplicationCore& app)
    {
        if (app.GetAtmosphereSky().enabled)
        {
            AtmosphereSkySettings off = app.GetAtmosphereSky();
            off.enabled = false;
            app.SetAtmosphereSky(off);
        }
        m_gpuSkyMeanHour = -100.0f;
        m_skyHour = -100.0f;
    }

    void CinemaSkyController::ApplyBakedSky(ApplicationCore& app, SunsetSky&& sky, float hour)
    {
        const double start = NowMs();
        m_skyMean = sky.meanRadiance;
        m_skyMaxRadiance = sky.maxRadiance;
        m_skyBuildMs = sky.buildMs;
        const uint32_t width = sky.width;
        const uint32_t height = sky.height;
        app.SetSkyboxHdrEquirectData(std::move(sky.rgb), width, height);
        app.SetSkyboxLoadFormat(ApplicationCore::SkyboxLoadFormat::HdrEquirect);
        app.RefreshEnvironmentAssets();
        m_skyHour = hour;
        m_skyApplied = true;
        ++m_skySwaps;
        m_skyApplyMs = float(NowMs() - start);
    }

    void CinemaSkyController::TickDayCycle(ApplicationCore& app, float deltaTime, LoopClock clock)
    {
        if (!m_dayCycleOn)
        {
            return;
        }
        const float period = (std::max)(m_dayCycle.Settings().periodSeconds, 1.0f);
        const float hoursPerSecond = 24.0f / period;
        const bool timeRuns = m_timePlaying && app.GetEditorMode() != EditorMode::Edit;
        if (timeRuns)
        {
            m_hour = std::fmod(m_hour + deltaTime * hoursPerSecond, 24.0f);
        }
        const auto hourGap = [](float a, float b)
        {
            const float d = std::fmod(std::fabs(a - b), 24.0f);   // m_skyHour < 0 = no sky yet: a large gap
            return (std::min)(d, 24.0f - d) + (b < 0.0f ? 24.0f : 0.0f);
        };
        if (m_gpuSky)
        {
            ApplyGpuSky(app, m_hour, clock);
        }
        else if (Tools::GetDebugOverlays(app).GetFrameRecorder().IsRecording())
        {
            // Recording: the sky of exactly this frame, baked synchronously (slow, but no lag and no seam).
            m_skyBaker.Wait();
            if (hourGap(m_hour, m_skyHour) > 1e-5f)
            {
                SunsetSky sky = CinemaSkyBaker::Bake(m_skySettings, m_atmosphere, MakeSkyRequest(m_hour));
                ApplyBakedSky(app, std::move(sky), m_hour);
            }
        }
        else
        {
            if (std::optional<SkyBakeResult> done = m_skyBaker.Poll())
            {
                m_skyBakeLatencyMs = done->sky.buildMs + done->iblMs;
                m_skyIblMs = done->iblMs;
                ApplyBakedSky(app, std::move(done->sky), done->request.hour);
                if (done->iblValid)
                {
                    // After RefreshEnvironmentAssets (which resets the IBL): the next upload takes this one.
                    app.AdoptPregeneratedIbl(std::move(done->ibl));
                }
            }
            if (!m_skyBaker.IsBusy() && hourGap(m_hour, m_skyHour) > (timeRuns ? kSkyRebakeHours : 1e-5f))
            {
                // Bake for where the sun will be when the bake lands, so the sky trails the light less.
                const float lead = timeRuns ? m_skyBakeLatencyMs * 1.0e-3f * hoursPerSecond : 0.0f;
                const float target = std::fmod(m_hour + lead, 24.0f);
                m_skyBaker.Start(m_skySettings, m_atmosphere, MakeSkyRequest(target));
            }
        }
        ApplyDayLight(app, m_dayCycle.Evaluate(m_hour));
    }

    void CinemaSkyController::SetDayCycle(ApplicationCore& app, bool on)
    {
        if (on == m_dayCycleOn)
        {
            return;
        }
        m_dayCycleOn = on;
        m_skyHour = -100.0f;
        if (!on)
        {
            m_timePlaying = false;
            m_skyBaker.Wait();
            DisableGpuSky(app);
            app.SetExposure(m_dayCycle.Settings().baseExposure);
            app.SetSkyAmbientIntensity(m_dayCycle.Settings().skyAmbient);
            DirectionalLight sun = MakeCinemaSunLight();
            m_sunElevation = sun.pitch;
            app.SetDirectionalLight(sun);
            ApplySky(app);
        }
    }

    std::string CinemaSkyController::TimeCommand(ApplicationCore& app, const std::vector<std::string>& args, LoopClock clock)
    {
        std::vector<std::string> options;
        for (const std::string& a : args)
        {
            if (a == "on" || a == "off")
            {
                SetDayCycle(app, a == "on");
            }
            else if (a == "play" || a == "pause")
            {
                if (a == "play")
                {
                    SetDayCycle(app, true);
                }
                m_timePlaying = (a == "play");
            }
            else if (a != "status")
            {
                options.push_back(a);
            }
        }
        std::map<std::string, std::string> values;
        if (!Debug::ParseKeyValues(options, { "hour", "start", "period", "adapt", "moon", "maxexp", "ambient", "noon" }, values))
        {
            return std::string("ERR usage: ") + kTimeUsage;
        }
        DayCycleSettings settings = m_dayCycle.Settings();
        bool reconfigure = false;
        for (const auto& [key, text] : values)
        {
            const std::optional<float> v = Debug::ParseFiniteFloat(text);
            if (!v)
            {
                return "ERR bad " + key;
            }
            if (key == "hour")
            {
                if (*v < 0.0f || *v >= 24.0f)
                {
                    return "ERR hour must be in [0, 24)";
                }
                m_hour = *v;
                SetDayCycle(app, true);
            }
            else if (key == "start")
            {
                if (*v < 0.0f || *v >= 24.0f)
                {
                    return "ERR start must be in [0, 24)";
                }
                m_dayStartHour = *v;
            }
            else if (key == "period")
            {
                if (*v < 1.0f)
                {
                    return "ERR period must be >= 1 s";
                }
                settings.periodSeconds = *v;
            }
            else if (key == "adapt")
            {
                settings.adaptation = std::clamp(*v, 0.0f, 1.0f);
                reconfigure = true;
            }
            else if (key == "moon")
            {
                settings.moonIntensity = (std::max)(*v, 0.0f);
                reconfigure = true;
            }
            else if (key == "maxexp")
            {
                if (*v < settings.minExposure)
                {
                    return "ERR maxexp must be >= minExposure";
                }
                settings.maxExposure = *v;
                reconfigure = true;
            }
            else if (key == "ambient")
            {
                if (*v != 0.0f && *v != 1.0f)
                {
                    return "ERR ambient must be 0 or 1";
                }
                // Only how the kept sky means are applied changes: no Configure / reference re-bake.
                m_dayCycle.SetAmbientFollowsSky(*v == 1.0f);
                settings.ambientFollowsSky = *v == 1.0f;
                if (*v == 0.0f)
                {
                    // Unscaled from here on; render.skyambient owns the value again.
                    app.SetSkyAmbientIntensity(settings.skyAmbient);
                }
            }
            else if (key == "noon")
            {
                settings.maxElevation = std::clamp(*v, 0.2f, 1.55f);
                reconfigure = true;
            }
        }
        if (reconfigure || settings.periodSeconds != m_dayCycle.Settings().periodSeconds)
        {
            m_skyBaker.Wait();
            m_dayCycle.Configure(settings, &m_atmosphere);
            // Configure resets the reference key; its sky mean comes from a bake at the reference elevation.
            const float referenceHour = m_dayCycle.EveningHourAtElevation(settings.referenceElevation);
            const SunsetSky refSky = CinemaSkyBaker::Bake(m_skySettings, m_atmosphere, MakeSkyRequest(referenceHour));
            m_dayCycle.SetReferenceSkyMean(refSky.meanRadiance);
            m_skyHour = -100.0f;
        }
        if (m_dayCycleOn)
        {
            TickDayCycle(app, 0.0f, clock);
        }
        const DayCycleLight light = m_dayCycle.Evaluate(m_hour);
        char buffer[400];
        std::snprintf(buffer, sizeof(buffer),
            "OK on=%d playing=%d hour=%.3f period=%.1f sunElev=%.3f moon=%d intensity=%.3f color=%.2f,%.2f,%.2f exposure=%.3f "
            "maxExp=%.2f ambient=%d skyAmbient=%.3f skyHour=%.3f skyMean=%.4f bakeMs=%.0f iblMs=%.0f applyMs=%.1f swaps=%u busy=%d",
            m_dayCycleOn ? 1 : 0, m_timePlaying ? 1 : 0, m_hour, m_dayCycle.Settings().periodSeconds, light.sunElevation,
            light.moonLight ? 1 : 0, light.intensity, light.color[0], light.color[1], light.color[2],
            app.GetExposure(), m_dayCycle.Settings().maxExposure, m_dayCycle.Settings().ambientFollowsSky ? 1 : 0,
            app.GetSkyAmbientIntensity(), m_skyHour, m_skyMean, m_skyBuildMs, m_skyIblMs, m_skyApplyMs, unsigned(m_skySwaps),
            m_skyBaker.IsBusy() ? 1 : 0);
        return buffer;
    }

    void CinemaSkyController::DrawUi(ApplicationCore& app, LoopClock clock)
    {
        bool dayCycle = m_dayCycleOn;
        if (UI::Checkbox("Day cycle", &dayCycle))
        {
            SetDayCycle(app, dayCycle);
        }
        if (!m_dayCycleOn)
        {
            return;
        }
        ImGui::SameLine();
        UI::Checkbox("Play time", &m_timePlaying);
        UI::SliderFloat("Hour", &m_hour, 0.0f, 23.99f, "%.2f");
        bool gpuSky = m_gpuSky;
        if (UI::Checkbox("GPU sky", &gpuSky))
        {
            SetGpuSky(app, gpuSky, clock);
        }
        if (!m_gpuSky)
        {
            return;
        }
        ImGui::SameLine();
        UI::SliderFloat("Stars", &m_starBrightness, 0.0f, 4.0f, "%.2f");
        UI::SliderFloat("Twinkle", &m_starTwinkle, 0.0f, 0.5f, "%.2f");
        ImGui::BeginDisabled(!m_starCatalogLoaded);
        UI::Checkbox("Real stars (BSC5)", &m_starCatalog);
        ImGui::EndDisabled();
        UI::Checkbox("Lit moon", &m_moonPerPixel);
        if (m_moonPerPixel)
        {
            float phaseDeg = m_dayCycle.Settings().moonPhase * 180.0f / kPi;
            if (UI::SliderFloat("Moon phase (deg, 0 = full)", &phaseDeg, 0.0f, 180.0f, "%.0f"))
            {
                m_dayCycle.SetMoonPhase(phaseDeg * kPi / 180.0f);
            }
            float sizeDeg = 2.0f * m_moonRadius * 180.0f / kPi;
            if (UI::SliderFloat("Moon size (deg)", &sizeDeg, 0.3f, 4.0f, "%.2f"))
            {
                m_moonRadius = 0.5f * sizeDeg * kPi / 180.0f;
            }
            UI::SliderFloat("Moon radiance", &m_moonRadiance, 0.1f, 10.0f, "%.2f");
        }
        // AP-1: haze of the same atmosphere over the scene (render.aerial).
        AerialPerspectiveSettings aerial = app.GetAerialPerspectiveSettings();
        bool aerialChanged = UI::Checkbox("Aerial perspective", &aerial.enabled);
        if (aerial.enabled)
        {
            aerialChanged |= UI::SliderFloat("Aerial distance scale", &aerial.distanceScale, 0.0f, 200.0f, "%.1f",
                                             ImGuiSliderFlags_Logarithmic);
            ImGui::SetItemTooltip("Atmosphere km per scene km (1 = physical; larger exaggerates the haze)");
        }
        if (aerialChanged)
        {
            app.SetAerialPerspectiveSettings(aerial);
        }
        int iblFaces = int(m_iblFacesPerFrame);
        if (UI::SliderInt("IBL faces / frame", &iblFaces, 1, 6))
        {
            m_iblFacesPerFrame = uint32_t(iblFaces);
        }
    }
}
