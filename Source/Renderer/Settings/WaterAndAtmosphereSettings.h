#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Settings
{
    struct OceanSurfaceShading
    {
        float absorption[3] = { 0.45f, 0.09f, 0.06f };    // Beer-Lambert sigma_a per metre (red goes first)
        float foamBrightness = 1.0f;
        float scatterColor[3] = { 0.015f, 0.07f, 0.09f };  // in-scattered colour of deep water
        // Crest back-light when looking towards the sun. 1.0 until 2026-11-11; 0.4 since, because at 1.0 the crests
        // drew bright green bands over the darker deep water of depthScattering.
        float sssStrength = 0.4f;
        float foamColor[3] = { 0.90f, 0.93f, 0.95f };
        float shoreFadeDepth = 0.3f;                        // m; thinner water fades into the backdrop
        float refractionStrength = 0.03f;                   // screen-UV offset per unit normal slope
        float roughness = 0.08f;                            // GGX roughness of the sun glint
        bool undersideWindow = true;                        // from below: Snell's window + total internal reflection
        // In-water single scattering (2026-11-11). On: the water body's colour is the radiance the water
        // scatters toward the viewer, sun and sky light both attenuated on their way down and back up
        // (analytic integral along the refracted view ray, see OceanSurface_PS), so deep water receives
        // little light and reads dark. Off: the older constant scatterColor x (1 - transmittance).
        bool depthScattering = true;
        float scattering[3] = { 0.004f, 0.009f, 0.016f };  // sigma_s per metre (look values, open-ocean order)
        float phaseG = 0.0f;                                // Henyey-Greenstein g of the in-water scattering
        float maxPath = 200.0f;                             // m; longest in-water path either model integrates
    };

    struct OceanRippleParams
    {
        bool  enabled = false;
        float patchSize = 20.0f;      // m covered by one tile of the slope field
        float strength = 1.0f;        // scales the slopes
        float slopeVariance = 0.0f;   // mean (sx^2 + sz^2) of the uploaded field, before strength
        float secondScale = 0.37f;    // second, rotated tap at patchSize * secondScale (hides the tiling)
        float secondWeight = 0.35f;   // its share; the first tap gets 1 - secondWeight
        // Caustics on receivers under the water (needs the ripples and Renderer::UpdateOceanSurfaceHeights).
        // Since 4e-2 DeferredLighting_PS scales the shadowed sun term of every underwater GBuffer pixel by the
        // ripple field's focusing 1/|det J|, J = I + d (1 - 1/1.33) H (H = ripple curvature, d = in-water sun
        // path), see WaterCaustics.hlsli. OceanSurface_PS no longer touches the backdrop.
        bool  causticEnabled = false;
        float causticStrength = 1.0f;
        float causticMaxGain = 4.0f;  // cap past the first focus
        float causticDepthFade = 3.0f; // m; exp(-path / fade), stands in for the blur of the sun disc
        // Beer-Lambert absorption of the sun along that in-water path, with OceanSurfaceShading::absorption.
        bool  causticSunAbsorption = true;
    };

    struct UnderwaterSettings
    {
        bool  enabled = true;
        float scattering = 0.08f;    // 1/m, grey sigma_s added to the absorption (by eye)
        float maxDistance = 60.0f;   // m, sky / far pixels
    };

    struct FoamThicknessSettings
    {
        bool enabled = false;
        float sharpness = 6.0f;   // k
        float midpoint = 0.6f;    // t0, in summed coverage
    };

    struct AerialPerspectiveSettings
    {
        bool  enabled = true;          // has an effect only while the atmosphere sky is on
        // Atmosphere km per scene metre = 0.001 * distanceScale (UE AerialPerspectiveViewDistanceScale).
        // 1 = physical: Rayleigh extinction is ~3% per km, so a scene of a few hundred metres barely changes.
        float distanceScale = 1.0f;
        float startKm = 0.0f;          // haze starts this far from the camera (UE AerialPerspectiveStartDepth)
        float maxKm = 32.0f;           // distance of the last froxel slice (the paper's 32 km)
    };
}

namespace SasamiEngine { using namespace Renderer::Settings; }
namespace SasamiEngine::inline Renderer { using namespace Settings; }
