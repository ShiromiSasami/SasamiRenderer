#include "WaveWind.h"

#include "imgui.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/UI/UILayout.h"
#include "Application/UI/UIParts.h"
#include "UI/UIText.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <optional>

namespace SasamiEngine::Sample::Wave
{
    namespace
    {
        double NowMs()
        {
            using Clock = std::chrono::steady_clock;
            return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        }
    }

    void WaveWind::ConfigureFoliage(SeaBedFunction groundHeight, float time)
    {
        m_foliage.Configure(WindFoliageSettings{}, groundHeight);
        m_foliage.Update(m_field, time);
    }

    bool WaveWind::UpdateFoliage(float time)
    {
        if (!m_foliageOn) {
            return false;
        }
        const double start = NowMs();
        m_foliage.Update(m_field, time);
        m_foliageMs = static_cast<float>(NowMs() - start);
        return true;
    }

    void WaveWind::BuildWaves(GerstnerWaveSet& waves)
    {
        if (m_windWaves) {
            const CoastalWindSettings& w = m_field.Settings();
            m_spectrumSettings.windSpeed = w.speed;
            m_spectrumSettings.windDirectionDeg = w.directionDeg;
            waves.SetWaves(BuildWindWaves(m_spectrumSettings, &m_spectrumInfo));
        } else {
            waves = GerstnerWaveSet::MakeDefault();
            m_spectrumInfo = {};
        }
        m_dirty = false;
    }

    std::string WaveWind::ApplySettings(const std::vector<std::string>& args)
    {
        CoastalWindSettings& w = m_field.MutableSettings();
        WindFoliageSettings& fs = m_foliage.MutableSettings();
        for (const std::string& arg : args) {
            if (arg == "status") {
                continue;
            }
            const size_t eq = arg.find('=');
            if (eq == std::string::npos) {
                return "ERR expected key=value, got " + arg;
            }
            const std::string key = arg.substr(0, eq);
            const std::optional<float> parsed = Application::Debug::ParseFiniteFloat(arg.substr(eq + 1));
            if (!parsed) {
                return "ERR bad " + key;
            }
            const float f = *parsed;
            if (key == "speed") {
                w.speed = std::clamp(f, 0.0f, 40.0f);
                m_dirty = true;
            } else if (key == "dir") {
                w.directionDeg = f;
                m_dirty = true;
            } else if (key == "gust") {
                w.gustStrength = std::clamp(f, 0.0f, 1.0f);
            } else if (key == "gustlen") {
                w.gustLength = (std::max)(f, 0.5f);
            } else if (key == "gustwidth") {
                w.gustWidth = (std::max)(f, 0.5f);
            } else if (key == "veer") {
                w.gustVeerDeg = std::clamp(f, 0.0f, 90.0f);
            } else if (key == "waves") {
                m_windWaves = f != 0.0f;
                m_dirty = true;
            } else if (key == "fetch") {
                m_spectrumSettings.fetch = std::clamp(f, 100.0f, 1.0e6f);
                m_dirty = true;
            } else if (key == "swell") {
                if (!Application::Debug::ToCount(f, 0u, 8u, m_spectrumSettings.swellWaves)) {
                    return "ERR bad " + key;
                }
                m_dirty = true;
            } else if (key == "ripples") {
                if (!Application::Debug::ToCount(f, 0u, 4u, m_spectrumSettings.rippleWaves)) {
                    return "ERR bad " + key;
                }
                m_dirty = true;
            } else if (key == "ripplelen") {
                m_spectrumSettings.rippleWavelength = (std::max)(f, 0.2f);
                m_dirty = true;
            } else if (key == "rippleamp") {
                m_spectrumSettings.rippleAmplitude = (std::max)(f, 0.0f);
                m_dirty = true;
            } else if (key == "foliage") {
                m_foliageOn = f != 0.0f;
            } else if (key == "stiff") {
                fs.stiffness = (std::max)(f, 0.0f);
            } else if (key == "maxbend") {
                fs.maxBend = (std::max)(f, 0.0f);
            } else if (key == "flutter") {
                fs.flutter = (std::max)(f, 0.0f);
            } else {
                return "ERR unknown key " + key;
            }
        }
        return "";
    }

    std::string WaveWind::StatusLine(float oceanMeanGust, float foliagePushMs, size_t foliageMeshIndex, float time) const
    {
        const CoastalWindSettings& w = m_field.Settings();
        const WindFoliageStats& f = m_foliage.Stats();
        char buf[768];
        std::snprintf(buf, sizeof(buf),
            "OK speed=%.2f dir=%.1f gust=%.2f gustlen=%.1f gustwidth=%.1f veer=%.1f waves=%d fetch=%.0f swell=%u ripples=%u "
            "peakLambda=%.2f Hs=%.3f HsEmpirical=%.3f alpha=%.5f oceanMeanGust=%.3f "
            "foliage=%d blades=%u bladeVerts=%u meanBend=%.3f maxBend=%.3f grassMeanGust=%.3f foliageMs=%.2f foliagePushMs=%.2f "
            "foliageIndex=%d t=%.2f",
            w.speed, w.directionDeg, w.gustStrength, w.gustLength, w.gustWidth, w.gustVeerDeg, m_windWaves ? 1 : 0,
            m_spectrumSettings.fetch, m_spectrumSettings.swellWaves, m_spectrumSettings.rippleWaves,
            m_spectrumInfo.peakWavelength, m_spectrumInfo.significantHeight, m_spectrumInfo.empiricalHeight,
            m_spectrumInfo.alpha, oceanMeanGust,
            m_foliageOn ? 1 : 0, f.blades, f.vertices, f.meanBend, f.maxBend, f.meanGust, m_foliageMs, foliagePushMs,
            foliageMeshIndex == SIZE_MAX ? -1 : static_cast<int>(foliageMeshIndex), time);
        return buf;
    }

    void WaveWind::DrawUi()
    {
        UI::Separator();
        ImGui::TextUnformatted("Wind (drives waves + grass)");
        CoastalWindSettings& w = m_field.MutableSettings();
        m_dirty |= UI::SliderFloat("Wind speed (m/s)", &w.speed, 0.0f, 25.0f);
        m_dirty |= UI::SliderFloat("Wind direction (deg)", &w.directionDeg, -180.0f, 180.0f);
        UI::SliderFloat("Gust strength", &w.gustStrength, 0.0f, 1.0f);
        UI::SliderFloat("Gust length (m)", &w.gustLength, 2.0f, 40.0f);
        m_dirty |= UI::Checkbox("Wind-driven waves", &m_windWaves);
        ImGui::SameLine();
        UI::Checkbox("Grass", &m_foliageOn);
        if (m_windWaves) {
            m_dirty |= UI::SliderFloat("Fetch (m)", &m_spectrumSettings.fetch, 500.0f, 50000.0f, "%.0f",
                ImGuiSliderFlags_Logarithmic);
            UI::Text("peak lambda %.2f m  Hs %.2f m (growth law %.2f)", m_spectrumInfo.peakWavelength,
                m_spectrumInfo.significantHeight, m_spectrumInfo.empiricalHeight);
        }
        const WindFoliageStats& f = m_foliage.Stats();
        UI::Text("grass %u blades  bend %.2f (max %.2f)  %.2f ms", f.blades, f.meanBend, f.maxBend, m_foliageMs);
    }
}
