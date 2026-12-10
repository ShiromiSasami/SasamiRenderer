#pragma once

#include "Loader/GltfSkinRig.h"
#include "Loader/ModelLoader.h"
#include "Application/Gameplay/MotionRetarget.h"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;

    // Text-to-motion stage C (task 20261024-todo010): plays a Kimodo SOMA77 BVH on the VRoid avatar.
    // The clip is retargeted every frame (Gameplay::SomaVroidRetarget) and all 65 primitives are skinned on the CPU
    // (SkinPoseBaker, the same skinning as the seated CinemaCharacter) and written through
    // UpdateStaticMeshDynamicVertices. Two unindexed vertices per primitive span the box the joints
    // sweep over the whole clip (plus a margin), because the renderer culls with the uploaded bounds.
    // Shares its meshes' topology with CinemaCharacter, so only one of the two may be shown
    // (FindSubmittedMesh matches by topology).
    class CinemaMotionActor
    {
    public:
        struct Placement
        {
            float position[3] = { 0.0f, 0.0f, 0.0f };   // world position of the avatar's origin (feet)
            float yawRad = 0.0f;                         // about +Y; 0 = the avatar faces -Z
        };

        // Loads the rig and meshes (first call only) and the clip, and (re)creates the model.
        bool Load(ApplicationCore& app, const std::string& bvhPath, const Placement& placement, bool rootMotion,
                  std::string& error);
        // Advances the clip and pushes the skinned vertices once the model has been submitted.
        void Update(ApplicationCore& app, float deltaTime);
        void Remove(ApplicationCore& app);
        // After ApplicationCore::ClearObjects deleted the model behind our back.
        void Forget() { m_model = nullptr; }
        bool IsShown() const { return m_model != nullptr; }

        void SetPlaying(bool playing) { m_playing = playing; }
        void SetTime(float seconds);
        void SetSpeed(float speed) { m_speed = speed; }
        // Hair / skirt / bust spring bones (task 20261102-todo229). On by default.
        void SetSprings(bool on);

        std::string Status() const;

    private:
        void EvaluatePose(float time, std::vector<std::array<float, 16>>& outGlobals) const;
        // Turns the spring joints in m_globals. `reset` puts the tails back on the pose first.
        void ApplySprings(float dt, bool reset);
        bool SkinAll(std::string& error);

        GltfSkinRig m_rig;
        std::vector<LoadedStaticMesh> m_bind;  // bind pose, as loaded
        bool m_assetsLoaded = false;

        Gameplay::SomaVroidRetarget m_motion;
        std::string m_path;
        Placement m_placement;
        bool m_rootMotion = false;

        StaticModel* m_model = nullptr;
        std::vector<Mesh> m_skinned;           // bind vertex count + 2 bounds corners each
        std::vector<size_t> m_meshIndex;       // submitted mesh index per primitive, SIZE_MAX until found
        std::vector<std::array<float, 16>> m_globals;   // world matrix per rig node for m_time
        float m_boundsMin[3] = {};
        float m_boundsMax[3] = {};
        float m_time = 0.0f;
        float m_speed = 1.0f;
        bool m_playing = true;
        bool m_dirty = false;                  // m_skinned holds a pose not yet pushed
        size_t m_found = 0;
        size_t m_duplicates = 0;
        size_t m_vertices = 0;
        float m_skinMs = 0.0f;
        float m_pushMs = 0.0f;

        Gameplay::SpringBoneSolver m_springs;
        std::vector<Gameplay::Mat4> m_springWorld;   // m_globals in the solver's type
        bool m_springOn = true;
        bool m_springFromVrm = false;          // false = chains found by bone name
        float m_springMs = 0.0f;
    };
}
