#pragma once

#include "Loader/GltfSkinRig.h"
#include "Gameplay/SkinPoseBaker.h"
#include "Gameplay/CharacterMovement.h"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application { class StaticModel; }

namespace SasamiEngine::Sample::Game
{
    using Application::Gameplay::Vec3;

    // Box every world-space mesh of the game reports to the renderer (its cull bounds): the arena, plus the
    // fall below it down to the respawn height.
    inline constexpr float WORLD_BOUNDS_MIN[3] = { -40.0f, -15.0f, -40.0f };
    inline constexpr float WORLD_BOUNDS_MAX[3] = { 40.0f, 8.0f, 40.0f };

    // The player's VRoid body, CPU skinned with a procedural walk (GltfSkinRig / SkinPoseBaker,
    // no clip): thighs and arms swing with the phase, knees bend on the forward swing, and the pose is lowered so
    // the lowest foot joint stays at its bind height. The skinned vertices are in world space; the mesh can be
    // hidden (the particle body is the default look) while it is still skinned for the particle targets.
    class GameAvatar
    {
    public:
        bool Load(std::string& error);
        bool Loaded() const { return !m_bind.empty(); }

        // Model-space globals of the walk pose. phase in cycles (period 1), walk = stride amount (0 = standing).
        void ComputeWalkGlobals(float phase, float walk, std::vector<std::array<float, 16>>& out) const;
        // Poses and skins in world space; `position` is on the ground between the feet, yaw as CharacterMovement.
        bool Pose(const Vec3& position, float yaw, float phase, float walk, std::string& error);

        // Creates (true) or deletes (false) the visible mesh; the skinning goes on either way.
        bool SetMeshVisible(ApplicationCore& app, bool visible, std::string& error);
        bool MeshVisible() const { return m_model != nullptr; }
        // Uploads the last pose to the visible mesh every frame (no-op when hidden).
        void Push(ApplicationCore& app);

        const std::vector<LoadedStaticMesh>& Bind() const { return m_bind; }
        // Every bind vertex of every primitive in order (the SurfaceSampleSet vertex list), last pose, 3 floats each.
        void GatherPosed(std::vector<float>& positions, std::vector<float>& normals) const;

        // Model-space joint position in `globals`, or false when the rig has no such joint.
        bool JointPosition(const std::vector<std::array<float, 16>>& globals, const char* name, Vec3& out) const;
        float BindFootHeight() const { return m_bindFootHeight; }
        double SkinMs() const { return m_skinMs; }
        size_t Found() const { return m_found; }
        size_t MeshCount() const { return m_skinned.size(); }

    private:
        float LowestFoot(const std::vector<std::array<float, 16>>& globals) const;

        GltfSkinRig m_rig;
        std::vector<LoadedStaticMesh> m_bind;
        std::vector<Mesh> m_skinned;               // bind vertices + 2 bounds corners per primitive
        std::vector<std::array<float, 16>> m_globals;
        std::vector<size_t> m_meshIndex;
        StaticModel* m_model = nullptr;
        size_t m_found = 0;
        size_t m_duplicates = 0;
        double m_skinMs = 0.0;

        struct Joints
        {
            int hips = -1, spine = -1;
            int upperLeg[2] = { -1, -1 }, lowerLeg[2] = { -1, -1 };
            int upperArm[2] = { -1, -1 }, lowerArm[2] = { -1, -1 };
            int feet[4] = { -1, -1, -1, -1 };   // L / R foot, L / R toe
            float armDownSign[2] = { 1.0f, 1.0f };
        } m_joints;
        float m_bindFootHeight = 0.0f;
    };
}
