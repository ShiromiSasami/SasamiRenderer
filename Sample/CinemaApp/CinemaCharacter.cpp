#include "CinemaCharacter.h"

#include "ApplicationCore.h"
#include "ApplicationResourcePaths.h"
#include "CinemaBeach.h"
#include "Object/StaticModel.h"
#include "Gameplay/SkinPoseBaker.h"

import Sasami.Common;

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

namespace SasamiEngine::inline Application
{
    namespace
    {
        constexpr const char* AVATAR_PATH = "Models/VRoidAvatarSampleD/AvatarSample_D.glb";
        // Added around the rest pose's bounds for the idle motion (breathing, hair tips).
        constexpr float BOUNDS_MARGIN = 0.15f;

        double NowMs()
        {
            using Clock = std::chrono::steady_clock;
            return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        }

        // Turns the model about +Y so its forward (-Z) points along (s, -c) = facing.
        void RotateXZ(float c, float s, float* v)
        {
            const float x = v[0];
            const float z = v[2];
            v[0] = c * x - s * z;
            v[2] = s * x + c * z;
        }

        Vertex BoundsCorner(const float p[3])
        {
            Vertex v{};
            std::memcpy(v.position, p, sizeof(v.position));
            v.normal[1] = 1.0f;
            v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
            return v;
        }

        float Distance(const std::array<float, 16>& a, const std::array<float, 16>& b)
        {
            const float dx = a[12] - b[12];
            const float dy = a[13] - b[13];
            const float dz = a[14] - b[14];
            return std::sqrt(dx * dx + dy * dy + dz * dz);
        }
    }

    bool CinemaCharacter::Build(ApplicationCore& app, const Placement& placement, const SitPoseParams& pose,
                                std::string& error)
    {
        const auto start = std::chrono::steady_clock::now();
        if (!m_assetsLoaded)
        {
            const std::string path = ApplicationResourcePaths::ResolveAssetPathString(AVATAR_PATH);
            GltfSkinRig rig;
            if (!ReadGltfSkinRig(path, rig, error))
            {
                error = "rig: " + error;
                return false;
            }
            std::vector<LoadedStaticMesh> meshes;
            if (!LoadStaticModelUncached(path, StaticModelFormat::Gltf, 1.0f, meshes))
            {
                error = "load failed " + path;
                return false;
            }
            if (meshes.size() != rig.primitives.size())
            {
                error = "primitive count mismatch " + std::to_string(meshes.size()) + " vs "
                    + std::to_string(rig.primitives.size());
                return false;
            }
            m_rig = std::move(rig);
            m_bind = std::move(meshes);
            m_assetsLoaded = true;
        }

        std::vector<JointRotation> rotations;
        if (!BuildSitPose(m_rig, pose, rotations, error))
        {
            return false;
        }

        float dx = placement.facing[0];
        float dz = placement.facing[1];
        const float length = std::sqrt(dx * dx + dz * dz);
        if (length < 1e-6f)
        {
            dx = -1.0f;
            dz = 0.0f;
        }
        else
        {
            dx /= length;
            dz /= length;
        }

        // Rest pose (no idle motion): placement anchor, bounds and the foot check.
        m_sitRotations = std::move(rotations);
        m_turnS = dx;
        m_turnC = -dz;
        std::vector<std::array<float, 16>> globals;
        PosedGlobals(0.0f, 0.0f, globals);
        m_skinned.resize(m_bind.size());
        for (size_t i = 0; i < m_bind.size(); ++i)
        {
            m_skinned[i] = m_bind[i].mesh;
        }
        // Skinned vertices end up in model space; the mesh node transform (identity here) is ignored.
        if (!SkinAllPrimitives(m_rig, m_bind, globals, m_skinned, error))
        {
            return false;
        }

        const int leftHip = m_rig.FindNode("J_Bip_L_UpperLeg");
        const int rightHip = m_rig.FindNode("J_Bip_R_UpperLeg");
        float anchor[3] = { 0.0f, 0.0f, 0.0f };
        for (int k = 0; k < 3; ++k)
        {
            anchor[k] = 0.5f * (globals[leftHip][12 + k] + globals[rightHip][12 + k]);
        }
        const float t[3] = {
            placement.seatTop[0] - anchor[0],
            placement.seatTop[1] + placement.thighClearance - anchor[1],
            placement.seatTop[2] - anchor[2],
        };

        // Lowest point near the feet against the sand, to see whether the feet float or sink.
        const float feetX = placement.seatTop[0] + 0.4f * dx;
        const float feetZ = placement.seatTop[2] + 0.4f * dz;
        float footGap = (std::numeric_limits<float>::max)();
        float lo[3] = { (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)() };
        float hi[3] = { -lo[0], -lo[1], -lo[2] };
        size_t triangles = 0;
        for (const Mesh& mesh : m_skinned)
        {
            for (const Vertex& v : mesh.vertices)
            {
                for (int k = 0; k < 3; ++k)
                {
                    lo[k] = (std::min)(lo[k], v.position[k]);
                    hi[k] = (std::max)(hi[k], v.position[k]);
                }
                const float wx = v.position[0] + t[0];
                const float wz = v.position[2] + t[2];
                if ((wx - feetX) * (wx - feetX) + (wz - feetZ) * (wz - feetZ) < 0.25f * 0.25f)
                {
                    footGap = (std::min)(footGap, v.position[1] + t[1] - Sample::Cinema::CinemaSeaBedHeight(wx, wz));
                }
            }
            triangles += mesh.indices.size() / 3;
        }
        for (int k = 0; k < 3; ++k)
        {
            lo[k] -= BOUNDS_MARGIN;
            hi[k] += BOUNDS_MARGIN;
        }
        for (Mesh& mesh : m_skinned)
        {
            mesh.vertices.push_back(BoundsCorner(lo));
            mesh.vertices.push_back(BoundsCorner(hi));
        }

        Remove(app);
        m_model = app.CreateStaticModel();
        if (!m_model)
        {
            error = "model creation failed";
            return false;
        }
        for (size_t i = 0; i < m_skinned.size(); ++i)
        {
            // VRoid exports MToon's emissive (the hair carries 0.26,0.28,0.41 and an emissive
            // texture) into glTF emissiveFactor. Under the PBR lighting and bloom of this scene that
            // made the hair glow, so the character is drawn without emission.
            SurfaceMaterial material = m_bind[i].material;
            material.emissive[0] = 0.0f;
            material.emissive[1] = 0.0f;
            material.emissive[2] = 0.0f;
            m_model->AddStaticMesh(m_skinned[i], material, m_bind[i].texturePath);
            m_model->SetDynamicVertices(i, true);
        }
        m_model->SetTranslation(t[0], t[1], t[2]);
        app.InvalidateRenderObjects();

        m_meshIndex.assign(m_skinned.size(), SIZE_MAX);
        m_posedTime = -1.0f;   // the uploaded vertices hold the rest pose; Update adds the idle motion
        m_written = false;
        m_triangles = triangles;
        m_footGap = footGap == (std::numeric_limits<float>::max)() ? 0.0f : footGap;
        m_bakeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return true;
    }

    void CinemaCharacter::PosedGlobals(float time, float loopSeconds, std::vector<std::array<float, 16>>& outGlobals) const
    {
        std::vector<JointRotation> rotations = m_sitRotations;
        AppendIdleRotations(m_rig, m_idle, time, loopSeconds, rotations);
        ComputePosedGlobals(m_rig, rotations, outGlobals);
        // Facing: every row (the node's axes and its position) turned about +Y.
        for (std::array<float, 16>& m : outGlobals)
        {
            for (int row = 0; row < 4; ++row)
            {
                RotateXZ(m_turnC, m_turnS, m.data() + row * 4);
            }
        }
    }

    bool CinemaCharacter::Pose(float time, float loopSeconds, std::string& error)
    {
        const double start = NowMs();
        std::vector<std::array<float, 16>> globals;
        PosedGlobals(time, loopSeconds, globals);
        const bool ok = SkinAllPrimitives(m_rig, m_bind, globals, m_skinned, error);
        m_skinMs = static_cast<float>(NowMs() - start);
        return ok;
    }

    void CinemaCharacter::SetIdle(const IdleMotionParams& idle)
    {
        m_idle = idle;
        m_posedTime = -1.0f;
    }

    void CinemaCharacter::Update(ApplicationCore& app, float time, float loopSeconds)
    {
        if (!m_model)
        {
            return;
        }
        const bool moving = m_idle.breathDeg != 0.0f || m_idle.hairDeg != 0.0f;
        if (m_posedTime < 0.0f || (moving && (time != m_posedTime || loopSeconds != m_posedLoop)))
        {
            std::string error;
            if (!Pose(time, loopSeconds, error))
            {
                Common::Logging::DebugLog(("CinemaCharacter: " + error + "\n").c_str());
                m_idle.breathDeg = 0.0f;   // stop retrying every frame; the last good pose stays
                m_idle.hairDeg = 0.0f;
                m_posedTime = time;
                return;
            }
            m_posedTime = time;
            m_posedLoop = loopSeconds;
        }
        // Pushed every frame, not only after a re-pose: InvalidateRenderObjects (e.g. cinema.water switching
        // the sea's path) re-submits every model from the vertices it was created with, and nothing tells us.
        m_written = PushDynamicMeshes(app, m_skinned, m_meshIndex, m_found, m_duplicates);
    }

    void CinemaCharacter::Remove(ApplicationCore& app)
    {
        if (m_model)
        {
            app.DeleteObject(m_model);
            m_model = nullptr;
            app.InvalidateRenderObjects();
        }
        m_meshIndex.clear();
        m_written = false;
        m_found = 0;
        m_duplicates = 0;
    }

    std::string CinemaCharacter::IdleCheck(float loopSeconds) const
    {
        if (!m_assetsLoaded)
        {
            return "ERR character not built";
        }
        std::vector<std::array<float, 16>> first;
        std::vector<std::array<float, 16>> globals;
        PosedGlobals(0.0f, loopSeconds, first);
        PosedGlobals(loopSeconds, loopSeconds, globals);
        float seam = 0.0f;
        for (size_t n = 0; n < first.size(); ++n)
        {
            seam = (std::max)(seam, Distance(first[n], globals[n]));
        }

        // The upper chest turns about its own joint; its top (the neck joint) shows the lift.
        const int chest = m_rig.FindNode("J_Bip_C_Neck");
        const int head = m_rig.FindNode("J_Bip_C_Head");
        const int hand = m_rig.FindNode("J_Bip_L_Hand");
        float chestMove = 0.0f;
        float headMove = 0.0f;
        float handMove = 0.0f;
        float hairMove = 0.0f;
        constexpr int SAMPLES = 64;
        for (int i = 1; i < SAMPLES; ++i)
        {
            PosedGlobals(loopSeconds * static_cast<float>(i) / SAMPLES, loopSeconds, globals);
            const auto move = [&](int node) { return node >= 0 ? Distance(first[node], globals[node]) : 0.0f; };
            chestMove = (std::max)(chestMove, move(chest));
            headMove = (std::max)(headMove, move(head));
            handMove = (std::max)(handMove, move(hand));
            for (size_t n = 0; n < m_rig.nodes.size(); ++n)
            {
                if (m_rig.nodes[n].name.rfind("HairJoint-", 0) == 0)
                {
                    hairMove = (std::max)(hairMove, move(static_cast<int>(n)));
                }
            }
        }
        char line[256];
        std::snprintf(line, sizeof(line),
            "OK breathCycles=%d hairCycles=%d seam=%.6f chestMove=%.4f headMove=%.4f handMove=%.4f hairMove=%.4f",
            IdleCyclesPerLoop(loopSeconds, m_idle.breathSeconds), IdleCyclesPerLoop(loopSeconds, m_idle.hairSeconds),
            seam, chestMove, headMove, handMove, hairMove);
        return line;
    }

    std::string CinemaCharacter::Status() const
    {
        char line[320];
        std::snprintf(line, sizeof(line),
            "shown=%d meshes=%zu tris=%zu joints=%zu bakeMs=%.1f footGap=%.3f breath=%.2f hair=%.2f posedTime=%.3f "
            "found=%zu/%zu dup=%zu written=%d skinMs=%.2f",
            m_model ? 1 : 0, m_skinned.size(), m_triangles, m_rig.skins.empty() ? size_t(0) : m_rig.skins[0].joints.size(),
            m_bakeMs, m_footGap, m_idle.breathDeg, m_idle.hairDeg, m_posedTime, m_found, m_skinned.size(), m_duplicates,
            m_written ? 1 : 0, m_skinMs);
        return line;
    }
}
