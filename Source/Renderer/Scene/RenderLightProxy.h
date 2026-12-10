#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Scene
{
    enum class DirectionalShadowMode : uint32_t
    {
        Single = 0u,
        Csm4   = 1u,
        Vsm    = 2u,  // VSM 1 cascade
        Vsm4   = 3u,  // VSM 4 cascades
    };

    enum class DirectionalShadowDepthRangeMode : uint32_t
    {
        Stable    = 0u,
        Optimized = 1u,
    };

    struct RenderDirectionalLight
    {
        float yaw = 0.7f;
        float pitch = 1.0f;
        float distance = 15.0f;
        float orthoHalf = 8.0f;
        float nearZ = 0.1f;
        float farZ = 40.0f;
        float color[3] = { 1.0f, 1.0f, 1.0f };
        float intensity = 1.0f;
        DirectionalShadowMode shadowMode = DirectionalShadowMode::Csm4;
        float shadowDistance = 48.0f;
        float cascadeDistributionExponent = 2.0f;
        float cascadeBlendFraction = 0.1f;
        DirectionalShadowDepthRangeMode depthRangeMode = DirectionalShadowDepthRangeMode::Stable;
        float depthBias = 1000.0f;
        float slopeScaleBias = 2.0f;
        float normalBias = 0.015f;
        float farBiasScale = 1.35f;
        // Screen-space contact shadows are multiplied into the directional visibility term.
        // Exposed so the two can be separated when diagnosing shadow artefacts.
        bool  contactShadowEnabled = true;
        // Vsm / Vsm4 only: two-layer Layered VSM (false = plain single-layer VSM).
        bool  vsmLayered = true;
    };

    struct RenderPointLight
    {
        float pos[3] = { 0.0f, 1.5f, 0.0f };
        float range = 5.0f;
        float color[3] = { 1.0f, 1.0f, 1.0f };
        float intensity = 1.0f;
        // Sphere light radius (Karis 2013 representative point, PBR_DirectLighting.hlsli). 0 = punctual.
        // Read by the DX12 raster lighting only (EvalPointLight); the other paths keep a point.
        float sourceRadius = 0.0f;
        // IES profile slot from LightSystem::LoadIesProfile (0 = none). Axis world down, horizontal 0 deg along +X.
        // Read by the DX12 deferred lighting only.
        uint32_t iesProfile = 0;
    };

    struct RenderSpotLight
    {
        float pos[3] = { 0.0f, 2.0f, -2.0f };
        float range = 6.0f;
        float yaw = 0.0f;
        float pitch = -0.6f;
        float color[3] = { 1.0f, 1.0f, 1.0f };
        float intensity = 1.0f;
        float innerAngle = 0.261799f; // 15 deg
        float outerAngle = 0.436332f; // 25 deg
        // Sphere light radius for the specular, as RenderPointLight::sourceRadius (EvalSpotLight). 0 = punctual.
        float sourceRadius = 0.0f;
        // IES profile slot as RenderPointLight::iesProfile; axis = the spot direction, horizontal 0 deg = yaw's right.
        uint32_t iesProfile = 0;
    };

    enum class AreaLightShape : uint32_t
    {
        Rect = 0u,
        Tube = 1u,
    };

    // LTC area light (PBR_AreaLight.hlsli). Rect: a width x height rectangle facing yaw/pitch.
    // Tube: a capsule of `length` along yaw/pitch with `radius`. intensity is the emitted radiance scale.
    struct RenderAreaLight
    {
        AreaLightShape shape = AreaLightShape::Rect;
        float pos[3] = { 0.0f, 2.0f, 0.0f };
        float yaw = 0.0f;
        float pitch = 1.5707963f;  // facing down (DirectionFromYawPitch: y = -sin(pitch))
        float width = 1.0f;        // rect: full width; tube: length
        float height = 0.5f;       // rect: full height; tube: radius
        float color[3] = { 1.0f, 1.0f, 1.0f };
        float intensity = 1.0f;
        bool twoSided = false;     // rect only
    };
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
