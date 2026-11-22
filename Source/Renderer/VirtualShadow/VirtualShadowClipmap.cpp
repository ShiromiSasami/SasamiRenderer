#include "Renderer/VirtualShadow/VirtualShadowClipmap.h"

#include "Foundation/Math/MathUtil.h"
#include "Foundation/Math/ViewProjection.h"
#include "Renderer/VirtualShadow/VirtualShadowLevelMath.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace SasamiEngine::Render::VirtualShadow
{
    namespace
    {
        void MultiplyRowMajor(const float a[16], const float b[16], float out[16])
        {
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 4; ++c) {
                    float sum = 0.0f;
                    for (int k = 0; k < 4; ++k) {
                        sum += a[r * 4 + k] * b[k * 4 + c];
                    }
                    out[r * 4 + c] = sum;
                }
            }
        }

        float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
    }

    void TransformPoint(const float m[16], const float p[3], float out[4])
    {
        for (int c = 0; c < 4; ++c) {
            out[c] = p[0] * m[0 * 4 + c] + p[1] * m[1 * 4 + c] + p[2] * m[2 * 4 + c] + m[3 * 4 + c];
        }
    }

    bool InvertMatrix4(const float m[16], float out[16])
    {
        // Gauss-Jordan with partial pivoting in double; the clipmap matrices are well conditioned.
        double a[4][8] = {};
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                a[r][c] = m[r * 4 + c];
            }
            a[r][4 + r] = 1.0;
        }
        for (int col = 0; col < 4; ++col) {
            int pivot = col;
            for (int r = col + 1; r < 4; ++r) {
                if (std::fabs(a[r][col]) > std::fabs(a[pivot][col])) {
                    pivot = r;
                }
            }
            if (std::fabs(a[pivot][col]) < 1e-30) {
                return false;
            }
            if (pivot != col) {
                for (int c = 0; c < 8; ++c) {
                    std::swap(a[pivot][c], a[col][c]);
                }
            }
            const double inv = 1.0 / a[col][col];
            for (int c = 0; c < 8; ++c) {
                a[col][c] *= inv;
            }
            for (int r = 0; r < 4; ++r) {
                if (r == col) {
                    continue;
                }
                const double f = a[r][col];
                for (int c = 0; c < 8; ++c) {
                    a[r][c] -= f * a[col][c];
                }
            }
        }
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                out[r * 4 + c] = static_cast<float>(a[r][4 + c]);
            }
        }
        return true;
    }

    void VirtualShadowClipmap::Build(const VirtualShadowSettings& settings, const float lightForward[3],
                                     const float cameraPos[3], float pixelAngle)
    {
        m_settings = settings;
        m_pixelAngle = pixelAngle;
        const float footprintScale = pixelAngle * static_cast<float>(VIRTUAL_SIZE) * 0.5f * std::exp2(settings.lodBias);
        m_footprintScaleSq = footprintScale * footprintScale;
        m_halfInvDepthRange = 0.5f / settings.depthRange;
        std::memcpy(m_forward, lightForward, sizeof(m_forward));
        Foundation::Math::Normalize(m_forward);
        float referenceUp[3] = { 0.0f, 1.0f, 0.0f };
        if (std::fabs(m_forward[1]) > 0.99f) {
            referenceUp[1] = 0.0f;
            referenceUp[2] = 1.0f;
        }
        // Left-handed basis (right = up x forward), like every other view in the engine.
        Foundation::Math::Cross(referenceUp, m_forward, m_right);
        Foundation::Math::Normalize(m_right);
        Foundation::Math::Cross(m_forward, m_right, m_up);
        Foundation::Math::Normalize(m_up);

        const float camRight = Dot(cameraPos, m_right);
        const float camUp = Dot(cameraPos, m_up);
        const float camForward = Dot(cameraPos, m_forward);

        m_levels.clear();
        m_levels.reserve(static_cast<size_t>((std::max)(settings.LevelCount(), 0)));
        for (int l = settings.firstLevel; l <= settings.lastLevel; ++l) {
            ClipmapLevel level{};
            level.level = l;
            level.radius = std::ldexp(1.0f, l);
            level.pageWorldSize = 2.0f * level.radius / static_cast<float>(PAGES_PER_AXIS);
            level.texelWorldSize = 2.0f * level.radius / static_cast<float>(VIRTUAL_SIZE);
            level.halfInvRadius = 0.5f / level.radius;
            // Snap the centre to whole pages; depth stays centred on the camera (unsnapped: the
            // ortho depth is linear, so a z shift moves no texel).
            const float snappedRight = std::round(camRight / level.pageWorldSize) * level.pageWorldSize;
            const float snappedUp = std::round(camUp / level.pageWorldSize) * level.pageWorldSize;
            for (int k = 0; k < 3; ++k) {
                level.center[k] = m_right[k] * snappedRight + m_up[k] * snappedUp + m_forward[k] * camForward;
            }
            float eye[3] = {};
            for (int k = 0; k < 3; ++k) {
                eye[k] = level.center[k] - m_forward[k] * settings.depthRange;
            }
            float view[16] = {};
            float proj[16] = {};
            Foundation::Math::BuildLookToView(eye, m_right, m_up, m_forward, view);
            Foundation::Math::BuildOrthoReverseZ(-level.radius, level.radius, -level.radius, level.radius,
                                                 0.0f, 2.0f * settings.depthRange, proj);
            MultiplyRowMajor(view, proj, level.viewProjection);
            InvertMatrix4(level.viewProjection, level.invViewProjection);
            m_levels.push_back(level);
        }
    }

    int VirtualShadowClipmap::SelectLevel(float distance) const
    {
        return SelectLevelFromSquaredDistance(distance * distance);
    }

    int VirtualShadowClipmap::SelectLevelFromSquaredDistance(float distanceSq) const
    {
        if (m_levels.empty()) {
            return -1;
        }
        // Texel size of level l is 2^(l+1) / VIRTUAL_SIZE; one pixel at distance d is d * pixelAngle.
        // Smallest l with texel >= pixel: 2^l >= d * pa * V / 2 (* 2^lodBias), i.e. the ceil-log2
        // of the square root of distanceSq * FootprintScaleSq(). Exact integer form, see
        // VirtualShadowLevelMath.h. The level's radius 2^l then also exceeds d while pa * V / 2 >= 1.
        const float dSq = (std::max)(distanceSq, 1e-8f);
        const int wanted = CeilLog2OfSqrt(dSq * m_footprintScaleSq);
        // Never pick a level the point lies outside of: 2^l >= d.
        const int minimum = CeilLog2OfSqrt(dSq);
        const int level = (std::max)(wanted, minimum);
        if (level > m_settings.lastLevel) {
            return -1;
        }
        return (std::max)(level, m_settings.firstLevel) - m_settings.firstLevel;
    }

    VirtualTexel VirtualShadowClipmap::Project(int levelIndex, const float worldPos[3]) const
    {
        VirtualTexel texel{};
        if (levelIndex < 0 || levelIndex >= static_cast<int>(m_levels.size())) {
            return texel;
        }
        const ClipmapLevel& level = m_levels[static_cast<size_t>(levelIndex)];
        const float rel[3] = { worldPos[0] - level.center[0], worldPos[1] - level.center[1], worldPos[2] - level.center[2] };
        // Same mapping as viewProjection: x/y = light right/up over the radius, z reverse-Z over
        // [-depthRange, +depthRange] around the centre. Multiplications only, in the order the GPU
        // twin uses (VirtualShadowPages_CS.hlsl ProjectToLevel).
        const float dotRight = rel[0] * m_right[0] + rel[1] * m_right[1] + rel[2] * m_right[2];
        const float dotUp = rel[0] * m_up[0] + rel[1] * m_up[1] + rel[2] * m_up[2];
        const float dotForward = rel[0] * m_forward[0] + rel[1] * m_forward[1] + rel[2] * m_forward[2];
        const float u = dotRight * level.halfInvRadius + 0.5f;
        const float v = 0.5f - dotUp * level.halfInvRadius;
        const float depth = 0.5f - dotForward * m_halfInvDepthRange;
        texel.x = u * static_cast<float>(VIRTUAL_SIZE);
        texel.y = v * static_cast<float>(VIRTUAL_SIZE);
        texel.depth = depth;
        texel.valid = u >= 0.0f && u < 1.0f && v >= 0.0f && v < 1.0f && depth >= 0.0f && depth <= 1.0f;
        return texel;
    }

    void VirtualShadowClipmap::Unproject(int levelIndex, float texelX, float texelY, float depth, float outWorld[3]) const
    {
        if (levelIndex < 0 || levelIndex >= static_cast<int>(m_levels.size())) {
            outWorld[0] = outWorld[1] = outWorld[2] = 0.0f;
            return;
        }
        const ClipmapLevel& level = m_levels[static_cast<size_t>(levelIndex)];
        const float a = (texelX / static_cast<float>(VIRTUAL_SIZE) * 2.0f - 1.0f) * level.radius;
        const float b = (1.0f - texelY / static_cast<float>(VIRTUAL_SIZE) * 2.0f) * level.radius;
        const float c = (0.5f - depth) * 2.0f * m_settings.depthRange;
        for (int k = 0; k < 3; ++k) {
            outWorld[k] = level.center[k] + m_right[k] * a + m_up[k] * b + m_forward[k] * c;
        }
    }
}
