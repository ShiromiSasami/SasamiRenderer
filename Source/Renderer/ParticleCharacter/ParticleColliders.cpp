#include "Renderer/ParticleCharacter/ParticleColliders.h"

#include "Renderer/Voxel/SdfSphereTracer.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Renderer::ParticleCharacter
{
    SweptSphereCollider::SweptSphereCollider(const float from[3], const float to[3], float radius, float dt)
        : m_radius(radius)
    {
        const float invDt = dt > 0.0f ? 1.0f / dt : 0.0f;
        for (int a = 0; a < 3; ++a) {
            m_from[a] = from[a];
            m_delta[a] = to[a] - from[a];
            m_velocity[a] = m_delta[a] * invDt;
        }
        m_deltaLength2 = m_delta[0] * m_delta[0] + m_delta[1] * m_delta[1] + m_delta[2] * m_delta[2];
    }

    bool SweptSphereCollider::Sample(const float p[3], float maxDistance, ParticleColliderSample& out) const
    {
        const float rel[3] = { p[0] - m_from[0], p[1] - m_from[1], p[2] - m_from[2] };
        float t = 0.0f;
        if (m_deltaLength2 > 1e-12f) {
            t = (rel[0] * m_delta[0] + rel[1] * m_delta[1] + rel[2] * m_delta[2]) / m_deltaLength2;
            t = (std::min)((std::max)(t, 0.0f), 1.0f);
        }
        const float r[3] = { rel[0] - m_delta[0] * t, rel[1] - m_delta[1] * t, rel[2] - m_delta[2] * t };
        const float len = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        out.distance = len - m_radius;
        if (out.distance > maxDistance) {
            return true;
        }
        if (len > 1e-6f) {
            for (int a = 0; a < 3; ++a) {
                out.normal[a] = r[a] / len;
            }
        } else if (m_deltaLength2 > 1e-12f) {
            // On the axis: out along the motion.
            const float inv = 1.0f / std::sqrt(m_deltaLength2);
            for (int a = 0; a < 3; ++a) {
                out.normal[a] = m_delta[a] * inv;
            }
        } else {
            out.normal[0] = 0.0f;
            out.normal[1] = 1.0f;
            out.normal[2] = 0.0f;
        }
        for (int a = 0; a < 3; ++a) {
            out.velocity[a] = m_velocity[a];
        }
        return true;
    }

    VoxelSdfCollider::VoxelSdfCollider(const Voxel::SignedDistanceGrid& field, const Voxel::VoxelGridDesc& desc)
        : m_field(field), m_desc(desc), m_invVoxel(desc.voxelSize > 0.0f ? 1.0f / desc.voxelSize : 0.0f)
    {
    }

    bool VoxelSdfCollider::Sample(const float p[3], float maxDistance, ParticleColliderSample& out) const
    {
        if (!(m_invVoxel > 0.0f) || m_field.VoxelCount() == 0) {
            return false;
        }
        const float v[3] = {
            (p[0] - m_desc.origin[0]) * m_invVoxel,
            (p[1] - m_desc.origin[1]) * m_invVoxel,
            (p[2] - m_desc.origin[2]) * m_invVoxel,
        };
        // Outside the grid box the trilinear lookup would clamp to the edge voxels and report them as
        // if they extended forever.
        if (!(v[0] >= 0.0f && v[1] >= 0.0f && v[2] >= 0.0f) ||
            v[0] > static_cast<float>(m_field.DimX()) || v[1] > static_cast<float>(m_field.DimY()) ||
            v[2] > static_cast<float>(m_field.DimZ())) {
            return false;
        }
        out.distance = Voxel::SampleSdfTrilinear(m_field, v[0], v[1], v[2]) * m_desc.voxelSize;
        if (out.distance > maxDistance) {
            return true;
        }
        const float g[3] = {
            Voxel::SampleSdfTrilinear(m_field, v[0] + 1.0f, v[1], v[2]) - Voxel::SampleSdfTrilinear(m_field, v[0] - 1.0f, v[1], v[2]),
            Voxel::SampleSdfTrilinear(m_field, v[0], v[1] + 1.0f, v[2]) - Voxel::SampleSdfTrilinear(m_field, v[0], v[1] - 1.0f, v[2]),
            Voxel::SampleSdfTrilinear(m_field, v[0], v[1], v[2] + 1.0f) - Voxel::SampleSdfTrilinear(m_field, v[0], v[1], v[2] - 1.0f),
        };
        const float len = std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
        if (len > 1e-6f) {
            for (int a = 0; a < 3; ++a) {
                out.normal[a] = g[a] / len;
            }
        } else {
            out.normal[0] = 0.0f;
            out.normal[1] = 1.0f;
            out.normal[2] = 0.0f;
        }
        out.velocity[0] = 0.0f;
        out.velocity[1] = 0.0f;
        out.velocity[2] = 0.0f;
        return true;
    }
}
