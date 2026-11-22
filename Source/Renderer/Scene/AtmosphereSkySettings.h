#pragma once

#include <cstdint>

namespace SasamiEngine::Render
{
    // Stage TD-2 (CinemaApp): the sky computed on the GPU every frame from the light directions, after UE's
    // SkyAtmosphere (Hillaire 2020, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique"):
    // transmittance LUT 256x64 and multiple-scattering LUT 32x32 (rebuilt only when the atmosphere changes),
    // sky-view LUT 256x128 lit by up to two lights (sun + moon, like UE's second atmosphere light), then the
    // skybox cube and its IBL (irradiance + GGX prefilter) re-rendered from it, so nothing is baked on the CPU
    // and nothing is swapped. Units follow the CPU bake (CinemaSunsetSky): radiance per unit illuminance
    // times the illuminance at the top of the atmosphere. DX12 only (D3D12 compute, like the old cube generator).
    struct AtmosphereSkySettings
    {
        bool enabled = false;
        float toSun[3] = { 0.0f, 1.0f, 0.0f };
        float sunIlluminance[3] = { 3.0f, 3.0f, 3.0f };   // top of the atmosphere
        float toMoon[3] = { 0.0f, -1.0f, 0.0f };
        float moonIlluminance[3] = { 0.0f, 0.0f, 0.0f };
        float mieScale = 1.0f;        // multiplies the Mie (haze) density; a change rebuilds the LUTs
        float skyScale = 1.0f;        // look multiplier on the in-scattered radiance
        float groundAlbedo = 0.1f;    // a change rebuilds the multiple-scattering LUT
        float viewerAltitude = 2.0f;  // m
        float horizonBlend = 0.08f;
        // Sun / moon discs: radiance E / (pi r^2) capped at E * discMaxPerIlluminance (the true sun disc is far
        // brighter than the tone mapper can use; the CPU bake caps it the same way). 0 radius hides them.
        float discRadius = 0.0093f;   // rad
        float discMaxPerIlluminance = 20.0f / 3.0f;   // below the horizon: horizon sky -> lit ground over this much -dir.y
        // Stars: hashed points on a sphere turned about the celestial pole; 0 hides them. The caller fades
        // this with the sun's elevation (UE does the same in BP_Sky_Sphere's material).
        float starIntensity = 0.0f;
        // false: the stars are drawn per screen pixel by the skybox pass (Skybox_HDR_PS, sharp at any resolution)
        // and left out of the sky cube, so the IBL and the sea reflection do not see them. true: baked into the cube.
        bool starsInCube = false;
        // World dir = R(starAxis, starRotation) * celestial dir (right-handed Rodrigues rotation). Pass the sun's
        // own diurnal axis and angle so the stars turn with the sun.
        float starAxis[3] = { 0.0f, -0.5f, 0.866f };
        float starRotation = 0.0f;    // rad
        // TD-3b twinkle (per-pixel stars only): log-normal scintillation exp(sigma n(t) - sigma^2 / 2), n of unit
        // variance, sigma = starTwinkle * airmass^1.5 (variance ~ airmass^3, Young 1967), capped at 1. starTime in
        // seconds; with starTwinklePeriod > 0 every twinkle frequency is a whole multiple of 1 / period, so a loop
        // of that length repeats exactly. 0 = steady stars.
        float starTwinkle = 0.0f;
        float starTime = 0.0f;
        float starTwinklePeriod = 0.0f;
        // TD-3c: cube faces of the irradiance + prefilter convolution redone per frame (1..6). Below 6 the IBL is a
        // round robin, each face up to 6/N frames old (UE SkyAtmosphere time-slices its real-time capture the same
        // way, over more frames). The visible sky cube and its mips are still redone every frame.
        uint32_t iblFacesPerFrame = 6;
        // TD-3e: per-pixel stars from the uploaded catalogue (Renderer::SetSkyStarCatalog) instead of the hashed field.
        bool starCatalog = false;
        // TD-4a: the moon drawn per screen pixel by the skybox pass (Skybox_Common.hlsli SkyMoonDisc) as a lit
        // sphere instead of a flat disc in the cube: Lommel-Seeliger surface (Jensen, Durand, Stark, Premoze, Dorsey
        // & Shirley 2001, "A Physically-Based Night Sky Model"), a procedural albedo map of maria and craters, the
        // terminator from toSun, faint earthshine on the night side (a fixed 0.4% in the shader). The cube then keeps only the sun disc; the
        // moon's in-scattering and its IBL contribution are unchanged. moonDiscRadiance is the radiance of albedo
        // 1 under full light, a look value picked so the face is not clipped at night exposure (no source).
        bool moonPerPixel = false;
        float moonDiscRadius = 0.0093f;   // rad
        float moonDiscRadiance = 2.0f;
    };

    struct AtmosphereSkyStats
    {
        bool active = false;          // the sky cube / IBL in use come from the atmosphere this frame
        uint32_t recordedFrames = 0;
        uint32_t lutBuilds = 0;       // transmittance + multiple-scattering rebuilds
        uint32_t skyFaceSize = 0;
        uint32_t prefilterFaceSize = 0;
        uint32_t iblFacesPerFrame = 6;   // TD-3c: as applied (clamped 1..6)
        bool starCatalogActive = false;  // TD-3e
        // TD-3: mean luminance of the upper hemisphere of the GPU sky cube (a few frames old); valid = read back.
        bool meanValid = false;
        float meanLuminance = 0.0f;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Render; }
