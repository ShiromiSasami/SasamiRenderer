#pragma once

#include "Renderer/ParticleCharacter/MolecularBody.h"
#include "Renderer/Voxel/CpuSurfaceVoxelizer.h"

namespace SasamiEngine::Renderer::Voxel
{
    class SignedDistanceGrid;
}

namespace SasamiEngine::Renderer::ParticleCharacter
{
    // Stage 5c: a sphere moved from `from` to `to` during one step of dt seconds. Sampled as the capsule
    // the sphere swept, so a fast sphere does not jump over particles between two frames; the surface
    // velocity is (to - from) / dt everywhere (0 when dt <= 0).
    class SweptSphereCollider final : public IParticleCollider
    {
    public:
        SweptSphereCollider(const float from[3], const float to[3], float radius, float dt);
        bool Sample(const float p[3], float maxDistance, ParticleColliderSample& out) const override;

    private:
        float m_from[3];
        float m_delta[3];
        float m_deltaLength2;
        float m_radius;
        float m_velocity[3];
    };

    // Stage 5c: a static voxel SDF (Voxel::SignedDistanceGrid in voxel units, placed by `desc`, e.g.
    // voxel.wind.overlay's window). Distances are trilinear between voxel centres (SampleSdfTrilinear)
    // times the voxel size; the normal is the central-difference gradient one voxel apart, (0, 1, 0)
    // where it vanishes (deep inside a clamped window SDF). Points outside the grid box are not sampled.
    // Voxel accurate only: the zero level sits on voxel faces, up to one voxel off the real surface.
    class VoxelSdfCollider final : public IParticleCollider
    {
    public:
        // Both are borrowed for the collider's lifetime.
        VoxelSdfCollider(const Voxel::SignedDistanceGrid& field, const Voxel::VoxelGridDesc& desc);
        bool Sample(const float p[3], float maxDistance, ParticleColliderSample& out) const override;

    private:
        const Voxel::SignedDistanceGrid& m_field;
        Voxel::VoxelGridDesc m_desc;
        float m_invVoxel;
    };
}

namespace SasamiEngine { using namespace Renderer; }
