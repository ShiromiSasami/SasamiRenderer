#pragma once

#include <cstdint>

namespace SasamiEngine::Renderer
{
    // One box reflection probe (RP-1/RP-2, static, DX12 raster path). A cube capture of the lit scene
    // (SceneColor before tone mapping) at `position`, GGX-prefiltered, sampled by DeferredLighting_PS with
    // box projection (Lagarde & Zanuttini 2012, "Local Image-based Lighting With Parallax-corrected
    // Cubemap"; split-sum of Karis 2013). Pixels inside [boxMin, boxMax] use it; it fades out over `fade`
    // metres inside the box faces. Overlapping probes blend smallest box first (ReflectionProbeSet).
    // The capture resolution is shared by all probes (ReflectionProbeSet::FaceSize).
    struct ReflectionProbeSettings
    {
        bool enabled = true;                    // sampled by the lighting (once a capture exists)
        float position[3] = { 0.0f, 1.5f, 0.0f };   // capture point (world), must lie inside the box
        float boxMin[3] = { -10.0f, 0.0f, -10.0f };
        float boxMax[3] = { 10.0f, 10.0f, 10.0f };
        float fade = 1.0f;                      // metres
        float intensity = 1.0f;
        float nearClip = 0.05f;
    };
}

namespace SasamiEngine { using namespace Renderer; }
