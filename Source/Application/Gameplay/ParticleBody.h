#pragma once

#include "Application/Debug/ParticleCharacterSceneMesh.h"
#include "Application/Loader/ModelLoader.h"
#include "Renderer/ParticleCharacter/MolecularBody.h"
#include "Renderer/ParticleCharacter/SurfaceSampleSet.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::Gameplay
{
    // A character body made of particles: points sampled once on the bind surface of skinned meshes (coloured from
    // their albedo textures) follow the posed vertices through a MolecularBody, drawn lit in the frame by
    // Debug::ParticleCharacterSceneMesh. The vertex lists passed in hold every bind vertex of every mesh in order
    // (3 floats each), in the space the particles live in.
    class ParticleBody
    {
    public:
        // floorY: free particles stop falling there.
        bool Build(const std::vector<LoadedStaticMesh>& bind, uint32_t count, uint32_t seed, float floorY,
                   std::string& error);
        uint32_t Count() const { return m_body.Count(); }

        // Every particle on its target, at rest.
        bool Reset(const std::vector<float>& positions, const std::vector<float>& normals);
        bool Step(const std::vector<float>& positions, const std::vector<float>& normals, float dt);

        // Creates the drawn mesh ("OK ..." / "ERR ..."); bounds are its cull box.
        std::string Show(ApplicationCore& app, const float boundsMin[3], const float boundsMax[3]);
        // False after scene.load (or anything else) deleted the drawn mesh.
        bool Shown(const ApplicationCore& app) { return m_mesh.IsEnabled(app); }
        // Draws the first `drawCount` particles; false while the mesh is not up yet.
        bool Push(ApplicationCore& app, uint32_t drawCount);

        Renderer::ParticleCharacter::MolecularBodySettings& Settings() { return m_settings; }
        float& Radius() { return m_radius; }
        float MaxTargetDistance() const { return m_body.MaxTargetDistance(m_targets.data()); }
        float MeanBond() const;
        double StepMs() const { return m_stepMs; }
        double PushMs() const { return m_mesh.LastPushMs(); }

    private:
        bool Interpolate(const std::vector<float>& positions, const std::vector<float>& normals);

        Renderer::ParticleCharacter::SurfaceSampleSet m_set;
        std::vector<uint32_t> m_colors;
        Renderer::ParticleCharacter::MolecularBody m_body;
        Renderer::ParticleCharacter::MolecularBodySettings m_settings;
        std::vector<float> m_targets;
        std::vector<float> m_normals;
        Debug::ParticleCharacterSceneMesh m_mesh;
        float m_radius = 0.014f;
        double m_stepMs = 0.0;
    };
}
