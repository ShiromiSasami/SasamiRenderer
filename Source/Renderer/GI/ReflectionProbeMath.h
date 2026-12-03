#pragma once

#include "Renderer/GI/ReflectionProbeSettings.h"
#include "Renderer/Scene/RenderCameraProxy.h"

#include <cstdint>

namespace SasamiEngine::Renderer::ReflectionProbeMath
{
    // CPU twins of the cube / box helpers the reflection probe uses on the GPU, so `render.probe selftest`
    // can check them without a capture.

    // Cubemap texel centre -> unit direction, same face order and orientation as CubemapTexelDirection in
    // Shaders/Compute/Sky/AtmosphereCommon.hlsli (+X, -X, +Y, -Y, +Z, -Z; D3D cube layout).
    void CubemapTexelDirection(uint32_t face, uint32_t x, uint32_t y, uint32_t faceSize, float outDir[3]);

    // View axes of cube face `face` (0..5) so that a 90-degree, aspect-1 camera at the probe renders exactly
    // that face: screen x = texel x, screen top = texel row 0. Left-handed (right = up x forward).
    void CubeFaceBasis(uint32_t face, float outRight[3], float outUp[3], float outForward[3]);

    // Camera proxy for capturing `face` from `position` (Common/Math/ViewProjection.h: BuildLookToView +
    // BuildPerspectiveReverseZ(1, 1, nearClip, farClip)). tanHalfFovY = 1, aspectRatio = 1.
    RenderCameraProxy BuildFaceCameraProxy(uint32_t face, const float position[3], float nearClip, float farClip);

    // Box-projected lookup direction (Lagarde & Zanuttini 2012, sec. "parallax-corrected cubemap"): the
    // reflection ray from `worldPos` along unit `r` hits the box [boxMin, boxMax] at H (worldPos inside the
    // box); returns H - probePos (not normalized). Same arithmetic as PBR_ReflectionProbe.hlsli.
    void BoxProjectDirection(const float worldPos[3], const float r[3], const float boxMin[3], const float boxMax[3],
                             const float probePos[3], float outDir[3]);

    // Weight of the probe at `worldPos`: saturate(distance to the nearest box face / fade); 0 outside.
    float BoxFadeWeight(const float worldPos[3], const float boxMin[3], const float boxMax[3], float fade);
}

namespace SasamiEngine { using namespace Renderer; }
