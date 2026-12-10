#include "Gameplay/ParticleBody.h"

#include "Application/Debug/ParticleSampleColors.h"

import Sasami.Common;

#include <algorithm>
#include <chrono>
#include <cstring>

namespace SasamiEngine::inline Application::Gameplay
{
    bool ParticleBody::Build(const std::vector<LoadedStaticMesh>& bind, uint32_t count, uint32_t seed, float floorY,
                             std::string& error)
    {
        // The sampler and the colour lookup take skinned meshes; the bones do not matter for either.
        SkinnedModelData model;
        for (const LoadedStaticMesh& source : bind) {
            Renderer::SkinnedMesh mesh;
            mesh.indices = source.mesh.indices;
            mesh.vertices.resize(source.mesh.vertices.size());
            for (size_t i = 0; i < mesh.vertices.size(); ++i) {
                const Renderer::Vertex& from = source.mesh.vertices[i];
                Renderer::SkinnedVertex& to = mesh.vertices[i];
                to = Renderer::SkinnedVertex{};
                std::memcpy(to.position, from.position, sizeof(to.position));
                std::memcpy(to.normal, from.normal, sizeof(to.normal));
                std::memcpy(to.color, from.color, sizeof(to.color));
                std::memcpy(to.uv, from.uv, sizeof(to.uv));
            }
            model.meshes.push_back(std::move(mesh));
            model.albedoTexturePaths.push_back(source.texturePath);
            model.materials.push_back(source.material);
        }
        if (!Renderer::ParticleCharacter::SampleSkinnedSurface(model.meshes, count, seed, m_set, error)) {
            error = "sample: " + error;
            return false;
        }
        Debug::ParticleSampleColorStats stats;
        Debug::BuildParticleSampleColors(model, m_set, m_colors, stats);
        m_targets.assign(static_cast<size_t>(count) * 3, 0.0f);
        m_normals.assign(static_cast<size_t>(count) * 3, 0.0f);
        m_settings.floorY = floorY;
        return true;
    }

    bool ParticleBody::Interpolate(const std::vector<float>& positions, const std::vector<float>& normals)
    {
        const size_t expected = static_cast<size_t>(m_set.vertexCount) * 3;
        if (m_set.samples.empty() || positions.size() != expected || normals.size() != expected) {
            return false;
        }
        Renderer::ParticleCharacter::InterpolateSamples(m_set, positions.data(), normals.data(), 3, m_targets.data(),
                                                        m_normals.data());
        return true;
    }

    bool ParticleBody::Reset(const std::vector<float>& positions, const std::vector<float>& normals)
    {
        if (!Interpolate(positions, normals)) {
            return false;
        }
        m_body.Reset(m_targets.data(), static_cast<uint32_t>(m_set.samples.size()), 1);
        return true;
    }

    bool ParticleBody::Step(const std::vector<float>& positions, const std::vector<float>& normals, float dt)
    {
        if (m_body.Count() == 0 || !Interpolate(positions, normals)) {
            return false;
        }
        const auto start = std::chrono::steady_clock::now();
        m_body.Step(m_targets.data(), m_normals.data(), dt, m_settings, true);
        m_stepMs = Common::Performance::MillisecondsSince(start);
        return true;
    }

    std::string ParticleBody::Show(ApplicationCore& app, const float boundsMin[3], const float boundsMax[3])
    {
        return m_mesh.Enable(app, m_body.Count(), boundsMin, boundsMax);
    }

    bool ParticleBody::Push(ApplicationCore& app, uint32_t drawCount)
    {
        return m_mesh.Update(app, m_body.Positions().data(), m_colors.empty() ? nullptr : m_colors.data(),
                             (std::min)(drawCount, m_body.Count()), m_radius);
    }

    float ParticleBody::MeanBond() const
    {
        const std::vector<float>& bonds = m_body.Bonds();
        double sum = 0.0;
        for (float b : bonds) {
            sum += b;
        }
        return bonds.empty() ? 0.0f : static_cast<float>(sum / static_cast<double>(bonds.size()));
    }
}
