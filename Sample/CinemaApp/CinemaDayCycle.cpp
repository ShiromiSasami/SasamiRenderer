#include "CinemaDayCycle.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr float kPi = 3.14159265358979f;
        constexpr float kViewerAltitudeKm = 2.0e-3f;

        float SmoothStep(float edge0, float edge1, float x)
        {
            const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }

        float MaxChannel(const float c[3])
        {
            return (std::max)(c[0], (std::max)(c[1], c[2]));
        }

        // DirectionalLight yaw/pitch of a travel direction (Math::DirectionFromYawPitch inverted).
        void YawPitchOf(const float travel[3], float& yaw, float& pitch)
        {
            pitch = std::asin(std::clamp(-travel[1], -1.0f, 1.0f));
            yaw = std::atan2(travel[0], travel[2]);
        }
    }

    void CinemaDayCycle::Configure(const DayCycleSettings& settings, const SunsetSkyAtmosphere* atmosphere)
    {
        m_settings = settings;
        m_atmosphere = atmosphere;
        float t[3] = { 1.0f, 1.0f, 1.0f };
        if (m_atmosphere)
        {
            m_atmosphere->Transmittance(kViewerAltitudeKm, std::sin(m_settings.referenceElevation), t);
        }
        m_referencePeak = (std::max)(MaxChannel(t), 1e-6f);
        m_referenceLight = Evaluate(EveningHourAtElevation(m_settings.referenceElevation));
        m_referenceKey = Key(m_referenceLight, 0.0f);
    }

    void CinemaDayCycle::SunDirection(float hour, float out[3]) const
    {
        // a = 0 at 06:00 (rising, +x), pi/2 at noon, pi at 18:00 (setting, -x).
        const float a = (hour - 6.0f) / 24.0f * 2.0f * kPi;
        const float tilt = 0.5f * kPi - m_settings.maxElevation;
        out[0] = std::cos(a);
        out[1] = std::sin(a) * std::cos(tilt);
        out[2] = std::sin(a) * std::sin(tilt);
    }

    float CinemaDayCycle::EveningHourAtElevation(float elevation) const
    {
        // sin(elevation) = sin(a) cos(tilt) on the descending half (a in [pi/2, pi]).
        const float tilt = 0.5f * kPi - m_settings.maxElevation;
        const float s = std::clamp(std::sin(elevation) / (std::max)(std::cos(tilt), 1e-4f), -1.0f, 1.0f);
        const float a = kPi - std::asin(s);
        return 6.0f + a / (2.0f * kPi) * 24.0f;
    }

    DayCycleLight CinemaDayCycle::Evaluate(float hour) const
    {
        DayCycleLight out;
        SunDirection(hour, out.toSun);
        float moonOpposite[3];
        SunDirection(hour - m_settings.moonPhase / (2.0f * kPi) * 24.0f, moonOpposite);
        for (int c = 0; c < 3; ++c)
        {
            out.toMoon[c] = -moonOpposite[c];
        }
        out.sunElevation = std::asin(std::clamp(out.toSun[1], -1.0f, 1.0f));
        out.moonElevation = std::asin(std::clamp(out.toMoon[1], -1.0f, 1.0f));

        float t[3] = { 1.0f, 1.0f, 1.0f };
        if (m_atmosphere)
        {
            m_atmosphere->Transmittance(kViewerAltitudeKm, out.toSun[1], t);
        }
        // Below the horizon the table is opaque; the fade keeps the last of the light continuous to the switch.
        const float fade = SmoothStep(m_settings.switchElevation, m_settings.switchElevation + m_settings.sunFadeBelow,
                                      out.sunElevation);
        const float moonFade = SmoothStep(-m_settings.switchElevation, -m_settings.switchElevation + m_settings.moonFade,
                                          out.moonElevation);
        out.moonWeight = m_settings.moonIntensity * moonFade;

        out.moonLight = out.sunElevation < m_settings.switchElevation;
        const float* towardLight = out.moonLight ? out.toMoon : out.toSun;
        const float travel[3] = { -towardLight[0], -towardLight[1], -towardLight[2] };
        YawPitchOf(travel, out.yaw, out.pitch);
        if (out.moonLight)
        {
            std::copy(m_settings.moonColor, m_settings.moonColor + 3, out.color);
            out.intensity = out.moonWeight;
        }
        else
        {
            // At and below the horizon the table is opaque (all 0); take the hue at a grazing elevation instead
            // so the colour stays the deep red of the last light while the fade takes the strength to 0.
            const float peak = MaxChannel(t);
            float hue[3] = { t[0], t[1], t[2] };
            constexpr float kGrazingMu = 0.01f;
            if (out.toSun[1] < kGrazingMu && m_atmosphere)
            {
                m_atmosphere->Transmittance(kViewerAltitudeKm, kGrazingMu, hue);
            }
            const float huePeak = (std::max)(MaxChannel(hue), 1e-6f);
            for (int c = 0; c < 3; ++c)
            {
                out.color[c] = hue[c] / huePeak;
            }
            out.intensity = m_settings.sunIrradiance * peak / m_referencePeak * fade;
        }
        return out;
    }

    float CinemaDayCycle::Key(const DayCycleLight& light, float skyMean) const
    {
        // Illuminance on a horizontal surface from the directional light plus the sky's mean radiance
        // (times pi, the irradiance of a uniform sky of that radiance).
        const float elevation = light.moonLight ? light.moonElevation : light.sunElevation;
        const float lum = 0.2126f * light.color[0] + 0.7152f * light.color[1] + 0.0722f * light.color[2];
        const float direct = light.intensity * lum * (std::max)(std::sin(elevation), 0.0f);
        return direct + kPi * skyMean + 1e-4f;
    }

    float CinemaDayCycle::Exposure(const DayCycleLight& light, float skyMean) const
    {
        const float ratio = m_referenceKey / Key(light, skyMean);
        const float exposure = m_settings.baseExposure * std::pow(ratio, m_settings.adaptation);
        return std::clamp(exposure, m_settings.minExposure, m_settings.maxExposure);
    }

    float CinemaDayCycle::SkyAmbient(float skyMean) const
    {
        if (!m_settings.ambientFollowsSky || m_referenceSkyMean <= 0.0f)
        {
            return m_settings.skyAmbient;
        }
        return m_settings.skyAmbient * std::clamp(skyMean / m_referenceSkyMean, 0.0f, 1.0f);
    }
}
