#include "SurfFoamMesh.h"

#include <algorithm>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr uint32_t kVerticesPerGrain = 6;
        constexpr uint32_t kBoundsVertices = 2;
        constexpr float kDirections[kVerticesPerGrain][3] = {
            { 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f },
            { 0.0f, 1.0f, 0.0f }, { 0.0f, -1.0f, 0.0f },
            { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f },
        };
        // Clockwise seen from outside, this engine's front face. The old counter-clockwise order made the
        // both-faces GBuffer flip every normal inward (gbuffer.normal showed the grains facing down).
        constexpr uint32_t kFaces[8][3] = {
            { 2, 4, 0 }, { 2, 1, 4 }, { 2, 5, 1 }, { 2, 0, 5 },
            { 3, 0, 4 }, { 3, 4, 1 }, { 3, 1, 5 }, { 3, 5, 0 },
        };
        // Base radius (m) and colour per SurfFoamKind; by eye, no source.
        constexpr float kRadius[3] = { 0.05f, 0.09f, 0.06f };
        // Foam lies flat on the water: its grains are squashed vertically.
        constexpr float kHeightScale[3] = { 1.0f, 0.35f, 1.0f };
        constexpr float kColor[3][3] = {
            { 0.96f, 0.98f, 1.00f },  // spray
            { 0.93f, 0.95f, 0.96f },  // foam
            { 0.70f, 0.88f, 0.95f },  // bubble
        };
    }

    void SurfFoamMesh::Configure(const float boundsMin[3], const float boundsMax[3])
    {
        m_mesh = {};
        m_mesh.vertices.assign(size_t(kMaxDrawn) * kVerticesPerGrain + kBoundsVertices, Vertex{});
        m_mesh.indices.reserve(size_t(kMaxDrawn) * 24);
        for (uint32_t g = 0; g < kMaxDrawn; ++g)
        {
            const uint32_t base = g * kVerticesPerGrain;
            for (const auto& f : kFaces)
            {
                m_mesh.indices.insert(m_mesh.indices.end(), { base + f[0], base + f[1], base + f[2] });
            }
        }
        m_hidden[0] = boundsMin[0];
        m_hidden[1] = boundsMin[1];
        m_hidden[2] = boundsMin[2];
        for (size_t i = 0; i < m_mesh.vertices.size(); ++i)
        {
            Vertex& v = m_mesh.vertices[i];
            const float* d = kDirections[i % kVerticesPerGrain];
            for (int c = 0; c < 3; ++c)
            {
                v.position[c] = m_hidden[c];
                v.normal[c] = d[c];
            }
            v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
        }
        Vertex* anchor = &m_mesh.vertices[size_t(kMaxDrawn) * kVerticesPerGrain];
        for (int c = 0; c < 3; ++c)
        {
            anchor[0].position[c] = boundsMin[c];
            anchor[1].position[c] = boundsMax[c];
        }
        m_drawn = 0;
        m_previousDrawn = 0;
        m_dirtyVertices = 0;
    }

    void SurfFoamMesh::Update(const SurfFoamParticles& particles)
    {
        const uint32_t count = (std::min)(particles.Count(), kMaxDrawn);
        const std::vector<float>& x = particles.Positions();
        const std::vector<uint8_t>& kind = particles.Kinds();
        const std::vector<float>& size = particles.Radii();
        const std::vector<float>& fade = particles.Fade();
        for (uint32_t p = 0; p < count; ++p)
        {
            const uint32_t k = (std::min)(uint32_t(kind[p]), 2u);
            const float r = kRadius[k] * size[p] * fade[p];
            Vertex* v = &m_mesh.vertices[size_t(p) * kVerticesPerGrain];
            for (uint32_t i = 0; i < kVerticesPerGrain; ++i)
            {
                for (int c = 0; c < 3; ++c)
                {
                    v[i].position[c] = x[size_t(p) * 3 + c] + kDirections[i][c] * r * (c == 1 ? kHeightScale[k] : 1.0f);
                    v[i].color[c] = kColor[k][c];
                }
            }
        }
        for (uint32_t p = count; p < m_previousDrawn; ++p)
        {
            Vertex* v = &m_mesh.vertices[size_t(p) * kVerticesPerGrain];
            for (uint32_t i = 0; i < kVerticesPerGrain; ++i)
            {
                for (int c = 0; c < 3; ++c)
                {
                    v[i].position[c] = m_hidden[c];
                }
            }
        }
        m_dirtyVertices = size_t((std::max)(count, m_previousDrawn)) * kVerticesPerGrain;
        m_previousDrawn = count;
        m_drawn = count;
    }
}
