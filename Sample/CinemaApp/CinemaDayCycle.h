#pragma once

#include "CinemaSunsetSky.h"

namespace SasamiEngine::Sample::Cinema
{
    // Stage TD-1: time of day -> sun, moon, the one directional light and an exposure target, so a shot can
    // run morning -> noon -> evening -> night -> morning as one loop (user, 2026-10-29: about a minute).
    // Sun path: a great circle tilted toward +z that rises at +x at 06:00, culminates at maxElevation at
    // 12:00 and sets at -x at 18:00 (the shot's sunset side). This is the shape of a real diurnal arc at
    // the equinox, with the latitude folded into maxElevation; it is not an ephemeris (no date, no
    // equation of time). The moon is placed opposite the sun (a full moon), so it rises as the sun sets.
    // Light: the renderer has one directional light. It follows the sun while the sun is above
    // switchElevation and the moon below it. Both intensities reach 0 at switchElevation (the sun's through
    // the atmosphere's transmittance plus a fade below the horizon, the moon's by a fade above it), so the
    // switch of direction happens at zero light and does not pop. The sun's colour and strength come from
    // the transmittance of the same atmosphere the sky is baked from; at the shot's reference elevation the
    // intensity equals the old fixed 3.0, so that frame looks as before.
    // Moonlight is tinted blue by convention for night scenes (scotopic blue shift; Jensen, Durand, Dorsey,
    // Stark, Shirley & Premoze 2001); its strength is a look value, not the real 1/400000 of the sun.
    // Exposure: partial adaptation to the sky's mean luminance plus the light's illuminance, normalised so
    // the reference elevation gets baseExposure; adaptation < 1 keeps the night darker than the day.
    struct DayCycleSettings
    {
        float periodSeconds = 300.0f;       // one full day (user, 2026-10-29: 5 minutes)
        float maxElevation = 1.05f;         // rad at noon (~60 deg)
        float sunIrradiance = 3.0f;         // at the reference elevation
        float referenceElevation = 0.16f;   // rad; the old fixed sunset (MakeCinemaSunLight)
        float switchElevation = -0.05f;     // rad of the SUN where the light swaps sun <-> moon
        float sunFadeBelow = 0.05f;         // rad over which the sun fades out before switchElevation
        // TD-4 (2026-12-06, user: the night read bright and grey): 0.45 -> 0.2 and a bluer tint; look values.
        float moonIntensity = 0.2f;
        float moonColor[3] = { 0.42f, 0.58f, 1.0f };
        float moonFade = 0.15f;             // rad of moon elevation over which moonlight fades in
        // TD-4a: sun-moon angle short of opposition (rad, 0 = full moon, pi/2 ~ quarter). The moon runs this
        // much behind the sun on the same diurnal circle (a waning moon rises later); not an ephemeris.
        float moonPhase = 0.0f;
        float baseExposure = 1.3f;          // RenderSettings::exposure at the reference elevation
        float adaptation = 0.6f;            // 0 = fixed exposure, 1 = full adaptation
        float minExposure = 0.6f;
        float maxExposure = 2.0f;           // TD-4: was 4, which lifted the night back to a grey dusk
        // TD-4: the renderer's sky ambient (render.skyambient, fixed hemisphere colours) lit the night sand as
        // brightly as the sunset one. It is scaled by sky mean / reference sky mean, capped at 1, so the day and
        // the reference frame keep skyAmbient and the night loses it with the sky. false = the day cycle leaves it alone.
        float skyAmbient = 0.5f;            // RenderSettings::skyAmbientIntensity at the reference elevation
        bool ambientFollowsSky = true;
    };

    struct DayCycleLight
    {
        float toSun[3] = {};
        float toMoon[3] = {};
        float sunElevation = 0.0f;   // rad
        float moonElevation = 0.0f;  // rad
        bool moonLight = false;      // the directional light follows the moon
        float yaw = 0.0f;            // DirectionalLight yaw / pitch of the light's travel direction
        float pitch = 0.0f;
        float color[3] = { 1.0f, 1.0f, 1.0f };
        float intensity = 0.0f;
        float moonWeight = 0.0f;     // irradiance of the moon in the sky bake
    };

    class CinemaDayCycle
    {
    public:
        void Configure(const DayCycleSettings& settings, const SunsetSkyAtmosphere* atmosphere);
        const DayCycleSettings& Settings() const { return m_settings; }
        // TD-4a: only the moon's place changes; the exposure reference (sun at referenceElevation) stays as is.
        void SetMoonPhase(float radians) { m_settings.moonPhase = radians; }
        void SetAmbientFollowsSky(bool on) { m_settings.ambientFollowsSky = on; }

        // hour in [0, 24); 06 sunrise, 12 noon, 18 sunset, 00 midnight.
        DayCycleLight Evaluate(float hour) const;
        // Hour at which the sun stands at elevation (rad) in the evening (12..18).
        float EveningHourAtElevation(float elevation) const;
        // Exposure for a frame whose sky has mean luminance skyMean (SunsetSky::meanRadiance).
        float Exposure(const DayCycleLight& light, float skyMean) const;
        // Exposure of the reference frame needs its sky mean once (from a bake at referenceElevation).
        void SetReferenceSkyMean(float skyMean)
        {
            m_referenceSkyMean = skyMean;
            m_referenceKey = Key(m_referenceLight, skyMean);
        }
        // Sky ambient intensity for a frame whose sky has mean luminance skyMean.
        float SkyAmbient(float skyMean) const;

    private:
        void SunDirection(float hour, float out[3]) const;
        float Key(const DayCycleLight& light, float skyMean) const;

        DayCycleSettings m_settings;
        const SunsetSkyAtmosphere* m_atmosphere = nullptr;
        float m_referencePeak = 1.0f;    // max channel of the sun's transmittance at referenceElevation
        DayCycleLight m_referenceLight;
        float m_referenceKey = 1.0f;
        float m_referenceSkyMean = 0.0f; // 0 = not known yet: SkyAmbient leaves skyAmbient unscaled
    };
}
