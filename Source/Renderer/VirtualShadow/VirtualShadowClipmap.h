#pragma once

#include "Renderer/VirtualShadow/VirtualShadowMapLayout.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer::VirtualShadow
{
    // One clipmap level: an orthographic reverse-Z light view centred on the camera, snapped to
    // whole pages in light space so a camera move shifts the level by whole pages only.
    struct ClipmapLevel
    {
        int level = 0;
        float radius = 0.0f;            // half extent in metres (2^level)
        float pageWorldSize = 0.0f;     // 2 * radius / PAGES_PER_AXIS
        float texelWorldSize = 0.0f;    // 2 * radius / VIRTUAL_SIZE
        float halfInvRadius = 0.0f;     // 0.5 / radius (Project multiplies, so the GPU twin matches)
        float center[3] = {};           // world-space centre of the level (snapped)
        // World -> clip, row vectors (ViewProjection.h), for rasterising casters. Lookups use
        // Project, which works relative to `center`: the matrix carries the eye depthRange metres
        // back, which costs float precision on the fine levels.
        float viewProjection[16] = {};
        float invViewProjection[16] = {};
    };

    struct VirtualTexel
    {
        bool valid = false;             // inside the level's xy square and depth range
        float x = 0.0f;                 // virtual texel coordinates, [0, VIRTUAL_SIZE)
        float y = 0.0f;
        float depth = 0.0f;             // reverse-Z NDC depth (1 near the light, 0 far)
    };

    class VirtualShadowClipmap
    {
    public:
        // lightForward: direction the light travels (unit). pixelAngle: world size of one screen
        // pixel per metre of distance (2 tan(fovY / 2) / renderHeight), drives level selection.
        void Build(const VirtualShadowSettings& settings, const float lightForward[3], const float cameraPos[3],
                   float pixelAngle);

        // Level index into Levels() for a point at `distance` metres from the camera: the finest
        // level whose texel is at least one screen pixel there (plus lodBias), clamped to the
        // range. -1 when even the last level does not reach that far.
        int SelectLevel(float distance) const;
        // Same from the squared distance (what page marking computes, CPU and GPU alike).
        int SelectLevelFromSquaredDistance(float distanceSq) const;
        VirtualTexel Project(int levelIndex, const float worldPos[3]) const;
        // Inverse of Project (texel coordinates and reverse-Z depth back to world).
        void Unproject(int levelIndex, float texelX, float texelY, float depth, float outWorld[3]) const;

        const std::vector<ClipmapLevel>& Levels() const { return m_levels; }
        const VirtualShadowSettings& Settings() const { return m_settings; }
        const float* LightRight() const { return m_right; }
        const float* LightUp() const { return m_up; }
        const float* LightForward() const { return m_forward; }
        // (pixelAngle * VIRTUAL_SIZE / 2 * 2^lodBias)^2: squared distance times this is the squared
        // radius the level must reach for one texel per pixel.
        float FootprintScaleSq() const { return m_footprintScaleSq; }
        float HalfInvDepthRange() const { return m_halfInvDepthRange; }

    private:
        VirtualShadowSettings m_settings{};
        std::vector<ClipmapLevel> m_levels;
        float m_right[3] = {};
        float m_up[3] = {};
        float m_forward[3] = {};
        float m_pixelAngle = 0.0f;
        float m_footprintScaleSq = 0.0f;
        float m_halfInvDepthRange = 0.0f;
    };

    void TransformPoint(const float m[16], const float p[3], float out[4]);
    bool InvertMatrix4(const float m[16], float out[16]);
}

namespace SasamiEngine { using namespace Renderer; }
