#pragma once

namespace SasamiEngine::inline Renderer::Effects
{
    // Cel shading controls, driven by the toon sample's UI. Global rather than per-material
    // because the GBuffer has no spare channel to carry them per surface.
    struct ToonSettings
    {
        float bandCount = 3.0f;
        float bandSoftness = 0.03f;
        float specularThreshold = 0.85f;
        float specularSoftness = 0.02f;
        float rimStrength = 0.25f;
        float rimPower = 3.0f;
        float specularIntensity = 0.25f;
        float shadowFloor = 0.28f;
        float ambientScale = 0.35f;
        float outlineWidth = 0.02f;
        float outlineColor[3] = { 0.05f, 0.04f, 0.05f };
        // Screen-space depth rim (Genshin-style): sample the GBuffer distance a few pixels
        // along the screen-projected normal; a much farther neighbour marks a silhouette.
        // depthRimWidth is in pixels at 1 m and shrinks with distance (0 disables).
        float depthRimWidth = 0.0f;
        float depthRimThreshold = 0.25f; // metres of distance jump that counts as an edge
        float depthRimStrength = 0.6f;
        // P1: colour multiplied into the shadow side of the diffuse ramp, full at the shadow floor,
        // fading to 1 at the lit band. (1,1,1) = the untinted ramp.
        float shadowTint[3] = { 1.0f, 1.0f, 1.0f };
        // P2: screen-space halftone over the shadow side of the ramp (ToonHalftoneFactor in PBR_BRDF.hlsli).
        // Ink coverage = shadow depth, so the dots grow toward the shadow floor. strength 0 = off.
        float halftoneStrength = 0.0f; // 0..1, how much an inked pixel darkens the diffuse
        float halftoneCellPx = 6.0f;   // screen cell size in pixels
        float halftoneAngleDeg = 45.0f;
        float halftoneMode = 0.0f;     // 0 = dots, 1 = lines
    };

    // ShadingModel::StylizedPbr (StylizedDiffuseWarp / StylizedRimTerm in PBR_BRDF.hlsli). Global like
    // ToonSettings. All of rampBlend, shadowColor and rimStrength at 0 shade exactly like Standard.
    // Defaults are look values (by eye), not measured.
    struct StylizedPbrSettings
    {
        float terminatorThreshold = 0.12f; // N.L x visibility where the warped diffuse crosses 0.5
        float terminatorSoftness = 0.08f;  // half width of the smoothstep around the threshold
        float rampBlend = 0.7f;            // 0 = Lambert, 1 = soft two-tone step
        float shadowColor[3] = { 0.10f, 0.07f, 0.16f }; // shadow side keeps this fraction of the key light
        float rimStrength = 0.4f;          // sky-facing rim, in units of the key light (0 = off, clamped to 4)
        float rimPower = 4.0f;
        bool outline = false;              // ToonEdge_PS lines on StylizedPbr pixels too (toon.outline values)
    };

    // Color grading in ToneMap_PS (SDR path only): ASC CDL v1.2 on the tone-mapped, still linear colour,
    // out = saturate(in * slope + offset)^power, then saturation around Rec.709 luma. Identity values
    // (slope 1, offset 0, power 1, saturation 1) leave the image unchanged even when enabled.
    struct ColorGradingSettings
    {
        bool enabled = false;
        float slope[3] = { 1.0f, 1.0f, 1.0f };
        float offset[3] = { 0.0f, 0.0f, 0.0f };
        float power[3] = { 1.0f, 1.0f, 1.0f };
        float saturation = 1.0f;
    };

    // Stylized sky (Skybox_HDR_PS, so the HDR panorama and the GPU atmosphere cube): pulls the sky toward a
    // three-colour gradient like Unity's Gradient ambient (sky / equator / ground). Colours are linear radiance
    // in the panorama's units (citrus_orchard_road_puresky: ~1.2 near the zenith, ~0.5 at the horizon).
    // out = lerp(sky, gradient, blend); the stars, the moon and the sun marker are added after it.
    struct SkyGradientSettings
    {
        bool enabled = false;
        float zenith[3] = { 0.55f, 1.05f, 2.10f };
        float horizon[3] = { 0.95f, 0.62f, 0.42f };
        float ground[3] = { 0.32f, 0.28f, 0.30f };
        float blend = 0.8f; // 0 = the sky as loaded, 1 = only the gradient
    };

    // W1 watercolor post-process (WatercolorRenderPass, Watercolor_PS.hlsl). Pigment density follows
    // MNPR (Montesdeoca et al. 2017) C' = C^(1 + d); edge darkening, granulation and depth-aware colour
    // bleeding after Bousseau et al. 2006 / Montesdeoca 2017. All values are look values (by eye).
    struct WatercolorSettings
    {
        bool  enabled = false;
        float density = 0.15f;         // base pigment density d (0 = colour unchanged)
        float edgeDarkening = 0.8f;    // extra density per unit of edge strength
        float edgeWidthPx = 2.0f;      // radius of the inner edge ring, pixels
        float granulation = 0.8f;      // k: pigment settling in paper valleys
        float bleed = 0.6f;            // 0..1 mix toward the depth-aware blurred colour
        float bleedRadiusPx = 20.0f;   // bleeding radius, pixels
        float bleedDepth = 0.03f;      // relative depth step a nearer tap may bleed over
        float paperScalePx = 3.0f;     // paper noise cell size, pixels
        float paperShade = 0.08f;      // paper height -> brightness variation
        float paperColor[3] = { 0.97f, 0.95f, 0.89f };
        // W2 (Bousseau et al. 2006 sec. 4 "wobbling"; MNPR dry-brush application). Both 0 = the W1 image.
        float wobblePx = 0.0f;         // hand tremor: max image offset in pixels, from low-frequency plane waves
        float wobbleScalePx = 48.0f;   // wobble wavelength base, pixels (waves of 2 / 2.9 / 4.3 x this)
        float dryBrush = 0.0f;         // 0..1: paper valleys stay unpainted, strongest along edges
        // W3 generalized Kuwahara wash (Papari et al. 2007, polynomial sectors of Kyprianidis et al. 2010).
        // A radius > 0 replaces the bleed (bleed / bleedRadiusPx / bleedDepth are then unused).
        float kuwaharaRadiusPx = 0.0f; // 0 = off, else 2..12 pixels
        float kuwaharaSharpness = 8.0f; // q: how strongly the smoothest sector wins (Papari's q = 8)
    };
}
