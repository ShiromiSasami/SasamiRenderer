#pragma once

#include "CinemaSitPose.h"
#include "Loader/ModelLoader.h"

#include <array>
#include <cstddef>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;

    // A VRoid character in a seated pose, skinned on the CPU (the avatar has 139 joints, over
    // Skeleton::kMaxBones) and added to the scene as one StaticModel. The idle motion (breathing, hair
    // sway; IdleMotionParams) is re-skinned whenever the loop time changes and written through
    // UpdateStaticMeshDynamicVertices like CinemaMotionActor. Two unindexed vertices per primitive span
    // the rest pose plus a margin, because the renderer culls with the uploaded bounds.
    class CinemaCharacter
    {
    public:
        struct Placement
        {
            float seatTop[3] = { 0.0f, 0.0f, 0.0f };   // centre of the seat's top face (world)
            float facing[2] = { -1.0f, 0.0f };         // xz direction the character looks along
            float thighClearance = 0.07f;              // hip-joint height above the seat top
        };

        // Loads (first call only), bakes the pose and (re)creates the model. Returns false with error.
        bool Build(ApplicationCore& app, const Placement& placement, const SitPoseParams& pose, std::string& error);
        // Re-poses for the loop time when it (or the idle settings) changed, and pushes the vertices.
        void Update(ApplicationCore& app, float time, float loopSeconds);
        void Remove(ApplicationCore& app);
        bool IsShown() const { return m_model != nullptr; }
        // After ApplicationCore::ClearObjects deleted the model behind our back.
        void Forget() { m_model = nullptr; }

        const IdleMotionParams& Idle() const { return m_idle; }
        void SetIdle(const IdleMotionParams& idle);

        // Without touching the model: largest joint movement between loop time 0 and loopSeconds (seam,
        // should be ~0), and the largest movement over the loop of the upper chest's top (neck joint), the
        // head, the left hand and any hair joint.
        std::string IdleCheck(float loopSeconds) const;

        std::string Status() const;   // "shown=1 tris=... joints=... bakeMs=..."

    private:
        bool Pose(float time, float loopSeconds, std::string& error);
        void PosedGlobals(float time, float loopSeconds, std::vector<std::array<float, 16>>& outGlobals) const;

        GltfSkinRig m_rig;
        std::vector<LoadedStaticMesh> m_bind;   // bind pose, as loaded
        bool m_assetsLoaded = false;

        std::vector<JointRotation> m_sitRotations;
        float m_turnC = 1.0f;                   // facing as a turn about +Y (RotateXZ)
        float m_turnS = 0.0f;
        IdleMotionParams m_idle;

        StaticModel* m_model = nullptr;
        std::vector<Mesh> m_skinned;            // bind vertex count + 2 bounds corners each
        std::vector<size_t> m_meshIndex;        // submitted mesh index per primitive
        float m_posedTime = -1.0f;              // loop time of m_skinned; -1 = re-pose at the next Update
        float m_posedLoop = 0.0f;
        bool m_written = false;                 // the last push reached every primitive
        size_t m_found = 0;
        size_t m_duplicates = 0;
        size_t m_triangles = 0;
        double m_bakeMs = 0.0;
        float m_skinMs = 0.0f;
        float m_footGap = 0.0f;
    };
}
