#include "CinemaMotionActor.h"

#include "ApplicationCore.h"
#include "ApplicationResourcePaths.h"
#include "Object/StaticModel.h"
#include "SkinPoseBaker.h"

import Sasami.Common;

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>

namespace SasamiEngine::Application
{
    namespace
    {
        constexpr const char* AVATAR_PATH = "Models/VRoidAvatarSampleD/AvatarSample_D.glb";
        // Mesh reaches past the joints (head top, hair, hands); added around the joints' sweep.
        constexpr float BOUNDS_MARGIN = 0.5f;

        double NowMs()
        {
            using Clock = std::chrono::steady_clock;
            return std::chrono::duration<double, std::milli>(Clock::now().time_since_epoch()).count();
        }

        Vertex BoundsCorner(const float p[3])
        {
            Vertex v{};
            std::memcpy(v.position, p, sizeof(v.position));
            v.normal[1] = 1.0f;
            v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
            return v;
        }
    }

    bool CinemaMotionActor::Load(ApplicationCore& app, const std::string& bvhPath, const Placement& placement,
                                 bool rootMotion, std::string& error)
    {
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
            for (size_t i = 0; i < meshes.size(); ++i)
            {
                if (meshes[i].mesh.vertices.size() != rig.primitives[i].vertexCount)
                {
                    error = "vertex count mismatch in primitive " + std::to_string(i);
                    return false;
                }
            }
            m_rig = std::move(rig);
            m_bind = std::move(meshes);
            m_assetsLoaded = true;
        }

        std::vector<Gameplay::RetargetNode> target(m_rig.nodes.size());
        for (size_t i = 0; i < target.size(); ++i)
        {
            target[i].name = m_rig.nodes[i].name;
            target[i].parent = m_rig.nodes[i].parent;
            std::memcpy(target[i].local.data(), m_rig.nodes[i].local, sizeof(m_rig.nodes[i].local));
        }
        if (!m_motion.Load(bvhPath, std::move(target), BuildParentFirstOrder(m_rig), error))
        {
            return false;
        }

        Remove(app);
        m_path = bvhPath;
        m_placement = placement;
        m_rootMotion = rootMotion;
        m_time = 0.0f;
        m_playing = true;

        // Box the joints sweep over the clip, sampled once per frame.
        float lo[3] = { (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)(), (std::numeric_limits<float>::max)() };
        float hi[3] = { -lo[0], -lo[1], -lo[2] };
        std::vector<std::array<float, 16>> globals;
        const uint32_t frames = (std::max)(m_motion.FrameCount(), 1u);
        for (uint32_t f = 0; f < frames; ++f)
        {
            EvaluatePose(static_cast<float>(f) * m_motion.FrameTime(), globals);
            for (const std::array<float, 16>& m : globals)
            {
                for (int k = 0; k < 3; ++k)
                {
                    lo[k] = (std::min)(lo[k], m[12 + k]);
                    hi[k] = (std::max)(hi[k], m[12 + k]);
                }
            }
        }
        for (int k = 0; k < 3; ++k)
        {
            m_boundsMin[k] = lo[k] - BOUNDS_MARGIN;
            m_boundsMax[k] = hi[k] + BOUNDS_MARGIN;
        }

        m_skinned.resize(m_bind.size());
        m_vertices = 0;
        for (size_t i = 0; i < m_bind.size(); ++i)
        {
            m_skinned[i] = m_bind[i].mesh;
            m_skinned[i].vertices.push_back(BoundsCorner(m_boundsMin));
            m_skinned[i].vertices.push_back(BoundsCorner(m_boundsMax));
            m_vertices += m_bind[i].mesh.vertices.size();
        }
        EvaluatePose(0.0f, m_globals);
        if (!SkinAll(error))
        {
            return false;
        }

        m_model = app.CreateStaticModel();
        if (!m_model)
        {
            error = "model creation failed";
            return false;
        }
        for (size_t i = 0; i < m_skinned.size(); ++i)
        {
            // No emission, as CinemaCharacter (VRoid's MToon emissive made the hair glow under bloom).
            SurfaceMaterial material = m_bind[i].material;
            material.emissive[0] = material.emissive[1] = material.emissive[2] = 0.0f;
            m_model->AddStaticMesh(m_skinned[i], material, m_bind[i].texturePath);
            m_model->SetDynamicVertices(i, true);
        }
        m_meshIndex.assign(m_skinned.size(), SIZE_MAX);
        m_dirty = false;   // the uploaded vertices already hold frame 0
        app.InvalidateRenderObjects();
        Common::Logging::DebugLog(("CinemaMotionActor: loaded " + m_path + " frames=" + std::to_string(m_motion.FrameCount())
            + " mapped=" + std::to_string(m_motion.MappedCount()) + "\n").c_str());
        return true;
    }

    void CinemaMotionActor::EvaluatePose(float time, std::vector<std::array<float, 16>>& outGlobals) const
    {
        m_motion.Evaluate(time, m_rootMotion, outGlobals);
        // Placement: turn by yaw about +Y (x' = c x + s z, z' = -s x + c z), then move. Rows 0..2 are the
        // node's axes, row 3 its position (GltfRigNode::local layout).
        const float c = std::cos(m_placement.yawRad);
        const float s = std::sin(m_placement.yawRad);
        for (std::array<float, 16>& m : outGlobals)
        {
            for (int row = 0; row < 4; ++row)
            {
                float* r = m.data() + row * 4;
                const float x = r[0];
                const float z = r[2];
                r[0] = c * x + s * z;
                r[2] = -s * x + c * z;
            }
            m[12] += m_placement.position[0];
            m[13] += m_placement.position[1];
            m[14] += m_placement.position[2];
        }
    }

    bool CinemaMotionActor::SkinAll(std::string& error)
    {
        const double start = NowMs();
        std::vector<std::string> errors(m_skinned.size());
        Common::JobSystem::ParallelFor(static_cast<uint32_t>(m_skinned.size()), [&](uint32_t i) {
            Mesh& mesh = m_skinned[i];
            const std::vector<Vertex>& bind = m_bind[i].mesh.vertices;
            std::copy(bind.begin(), bind.end(), mesh.vertices.begin());
            SkinPrimitiveToPose(m_rig, i, m_globals, mesh, errors[i]);
        });
        m_skinMs = static_cast<float>(NowMs() - start);
        for (size_t i = 0; i < errors.size(); ++i)
        {
            if (!errors[i].empty())
            {
                error = "skin " + std::to_string(i) + ": " + errors[i];
                return false;
            }
        }
        return true;
    }

    void CinemaMotionActor::SetTime(float seconds)
    {
        m_time = seconds;
        m_playing = false;
        if (m_motion.IsLoaded())
        {
            EvaluatePose(m_time, m_globals);
            std::string error;
            m_dirty = SkinAll(error);
        }
    }

    void CinemaMotionActor::Update(ApplicationCore& app, float deltaTime)
    {
        if (!m_model || !m_motion.IsLoaded())
        {
            return;
        }
        if (m_playing)
        {
            const float duration = m_motion.Duration();
            m_time = duration > 0.0f ? std::fmod(m_time + deltaTime * m_speed, duration) : 0.0f;
            if (m_time < 0.0f)
            {
                m_time += duration;
            }
            EvaluatePose(m_time, m_globals);
            std::string error;
            m_dirty = SkinAll(error);
            if (!m_dirty)
            {
                Common::Logging::DebugLog(("CinemaMotionActor: " + error + "\n").c_str());
                m_playing = false;
            }
        }
        if (!m_dirty)
        {
            return;
        }

        const double start = NowMs();
        size_t found = 0;
        size_t duplicates = 0;
        bool allWritten = true;
        for (size_t i = 0; i < m_skinned.size(); ++i)
        {
            const Mesh& mesh = m_skinned[i];
            if (!app.SubmittedMeshHasVertexCount(m_meshIndex[i], mesh.vertices.size()))
            {
                m_meshIndex[i] = app.FindSubmittedMesh(mesh);
            }
            if (m_meshIndex[i] == SIZE_MAX)
            {
                allWritten = false;
                continue;
            }
            ++found;
            duplicates += std::count(m_meshIndex.begin(), m_meshIndex.begin() + i, m_meshIndex[i]) > 0 ? 1u : 0u;
            allWritten &= app.UpdateStaticMeshDynamicVertices(m_meshIndex[i], mesh.vertices.data(), mesh.vertices.size(),
                                                              0, mesh.vertices.size());
        }
        m_found = found;
        m_duplicates = duplicates;
        m_dirty = !allWritten;
        m_pushMs = static_cast<float>(NowMs() - start);
    }

    void CinemaMotionActor::Remove(ApplicationCore& app)
    {
        if (m_model)
        {
            app.DeleteObject(m_model);
            m_model = nullptr;
            app.InvalidateRenderObjects();
        }
        m_meshIndex.clear();
        m_found = 0;
        m_duplicates = 0;
    }

    std::string CinemaMotionActor::Status() const
    {
        if (!m_motion.IsLoaded())
        {
            return "shown=0 loaded=0";
        }
        const auto at = [&](const char* name) -> const float* {
            const int node = m_rig.FindNode(name);
            return node >= 0 && static_cast<size_t>(node) < m_globals.size() ? m_globals[node].data() + 12 : nullptr;
        };
        const float* hips = at("J_Bip_C_Hips");
        const float* leftHand = at("J_Bip_L_Hand");
        // The avatar's left in world space: rig -X turned by the placement yaw.
        const float leftX = -std::cos(m_placement.yawRad);
        const float leftZ = std::sin(m_placement.yawRad);
        float leftHandSide = 0.0f;
        if (hips && leftHand)
        {
            leftHandSide = (leftHand[0] - hips[0]) * leftX + (leftHand[2] - hips[2]) * leftZ;
        }
        float lowestFoot = (std::numeric_limits<float>::max)();
        for (const char* name : { "J_Bip_L_Foot", "J_Bip_R_Foot", "J_Bip_L_ToeBase", "J_Bip_R_ToeBase" })
        {
            if (const float* p = at(name))
            {
                lowestFoot = (std::min)(lowestFoot, p[1]);
            }
        }

        char line[768];
        std::snprintf(line, sizeof(line),
            "shown=%d path=%s frames=%u fps=%.1f duration=%.3f time=%.3f playing=%d speed=%.2f root=%d mapped=%zu "
            "scale=%.3f found=%zu/%zu dup=%zu verts=%zu skinMs=%.2f pushMs=%.2f hips=%.3f,%.3f,%.3f "
            "leftHandSide=%.3f footAboveGround=%.3f bounds=%.2f,%.2f,%.2f..%.2f,%.2f,%.2f",
            m_model ? 1 : 0, m_path.c_str(), m_motion.FrameCount(),
            m_motion.FrameTime() > 0.0f ? 1.0f / m_motion.FrameTime() : 0.0f, m_motion.Duration(), m_time,
            m_playing ? 1 : 0, m_speed, m_rootMotion ? 1 : 0, m_motion.MappedCount(), m_motion.Scale(), m_found,
            m_skinned.size(), m_duplicates, m_vertices, m_skinMs, m_pushMs, hips ? hips[0] : 0.0f, hips ? hips[1] : 0.0f,
            hips ? hips[2] : 0.0f, leftHandSide, lowestFoot - m_placement.position[1], m_boundsMin[0], m_boundsMin[1],
            m_boundsMin[2], m_boundsMax[0], m_boundsMax[1], m_boundsMax[2]);
        return line;
    }
}
