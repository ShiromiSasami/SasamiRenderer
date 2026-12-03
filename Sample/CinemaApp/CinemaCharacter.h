#pragma once

#include "CinemaSitPose.h"

#include <string>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class StaticModel;

    // A VRoid character baked into a seated pose on the CPU and added to the scene as one
    // StaticModel (no runtime skinning: the avatar has 139 joints, over Skeleton::kMaxBones).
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
        void Remove(ApplicationCore& app);
        bool IsShown() const { return m_model != nullptr; }
        // After ApplicationCore::ClearObjects deleted the model behind our back.
        void Forget() { m_model = nullptr; }

        std::string Status() const;   // "shown=1 tris=... joints=... bakeMs=..."

    private:
        GltfSkinRig m_rig;
        bool m_rigLoaded = false;
        StaticModel* m_model = nullptr;
        size_t m_triangles = 0;
        size_t m_meshes = 0;
        double m_bakeMs = 0.0;
        float m_footGap = 0.0f;
    };
}
