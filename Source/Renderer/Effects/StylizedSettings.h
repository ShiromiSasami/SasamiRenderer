#pragma once

namespace SasamiEngine::Renderer::Effects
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
    };
}
