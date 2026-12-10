#include "GameAvatar.h"

#include "ApplicationCore.h"
#include "ApplicationResourcePaths.h"
#include "Object/StaticModel.h"

import Sasami.Common;

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <limits>

namespace SasamiEngine::Sample::Game
{
    namespace
    {
        constexpr const char* AVATAR_PATH = "Models/VRoidAvatarSampleD/AvatarSample_D.glb";
        constexpr float PI = 3.14159265f;
        constexpr float DEG = PI / 180.0f;
        // Walk amplitudes in degrees at walk = 1 (VRoid bind: T-pose facing -Z, +Y up; rotations in model space).
        constexpr float THIGH_SWING = 30.0f;     // +X = thigh forward
        constexpr float KNEE_BASE = 10.0f;       // -X = shin back
        constexpr float KNEE_SWING = 35.0f;      // extra bend while the leg swings forward
        constexpr float ARM_DOWN = 70.0f;        // from the T-pose, always
        constexpr float ARM_SWING = 25.0f;       // opposite to the leg on the same side
        constexpr float ELBOW_BASE = 15.0f;      // +X = forearm forward
        constexpr float ELBOW_WALK = 15.0f;
        constexpr float SPINE_LEAN = 5.0f;       // -X = lean forward

        Application::Meshes::Vertex BoundsCorner(const float p[3])
        {
            Application::Meshes::Vertex v{};
            std::memcpy(v.position, p, sizeof(v.position));
            v.normal[1] = 1.0f;
            v.color[0] = v.color[1] = v.color[2] = v.color[3] = 1.0f;
            return v;
        }
    }

    bool GameAvatar::Load(std::string& error)
    {
        const std::string path = ApplicationResourcePaths::ResolveAssetPathString(AVATAR_PATH);
        GltfSkinRig rig;
        if (!ReadGltfSkinRig(path, rig, error)) {
            error = "rig: " + error;
            return false;
        }
        std::vector<LoadedStaticMesh> meshes;
        if (!LoadStaticModelUncached(path, StaticModelFormat::Gltf, 1.0f, meshes)) {
            error = "load failed " + path;
            return false;
        }
        if (meshes.size() != rig.primitives.size()) {
            error = "primitive count mismatch " + std::to_string(meshes.size()) + " vs " + std::to_string(rig.primitives.size());
            return false;
        }
        for (size_t i = 0; i < meshes.size(); ++i) {
            if (meshes[i].mesh.vertices.size() != rig.primitives[i].vertexCount) {
                error = "vertex count mismatch in primitive " + std::to_string(i);
                return false;
            }
        }
        m_rig = std::move(rig);

        const char* SIDE[2] = { "L", "R" };
        Joints& j = m_joints;
        j.hips = m_rig.FindNode("J_Bip_C_Hips");
        j.spine = m_rig.FindNode("J_Bip_C_Spine");
        for (int s = 0; s < 2; ++s) {
            const std::string prefix = std::string("J_Bip_") + SIDE[s] + "_";
            j.upperLeg[s] = m_rig.FindNode(prefix + "UpperLeg");
            j.lowerLeg[s] = m_rig.FindNode(prefix + "LowerLeg");
            j.upperArm[s] = m_rig.FindNode(prefix + "UpperArm");
            j.lowerArm[s] = m_rig.FindNode(prefix + "LowerArm");
            j.feet[s] = m_rig.FindNode(prefix + "Foot");
            j.feet[2 + s] = m_rig.FindNode(prefix + "ToeBase");
        }
        if (j.upperLeg[0] < 0 || j.upperLeg[1] < 0 || j.lowerLeg[0] < 0 || j.lowerLeg[1] < 0 || j.feet[0] < 0 || j.feet[1] < 0) {
            error = "leg joints not found";
            return false;
        }

        std::vector<std::array<float, 16>> bindGlobals;
        ComputePosedGlobals(m_rig, {}, bindGlobals);
        for (int s = 0; s < 2; ++s) {
            // The arm points along +X or -X in the T-pose; lowering it is a Z turn of the matching sign.
            if (j.upperArm[s] >= 0 && j.lowerArm[s] >= 0) {
                j.armDownSign[s] = bindGlobals[j.lowerArm[s]][12] - bindGlobals[j.upperArm[s]][12] < 0.0f ? 1.0f : -1.0f;
            }
        }
        m_bindFootHeight = LowestFoot(bindGlobals);

        m_bind = std::move(meshes);
        m_skinned.resize(m_bind.size());
        for (size_t i = 0; i < m_bind.size(); ++i) {
            m_skinned[i] = m_bind[i].mesh;
            m_skinned[i].vertices.push_back(BoundsCorner(WORLD_BOUNDS_MIN));
            m_skinned[i].vertices.push_back(BoundsCorner(WORLD_BOUNDS_MAX));
        }
        m_meshIndex.assign(m_skinned.size(), SIZE_MAX);
        return true;
    }

    float GameAvatar::LowestFoot(const std::vector<std::array<float, 16>>& globals) const
    {
        float lowest = (std::numeric_limits<float>::max)();
        for (int node : m_joints.feet) {
            if (node >= 0 && static_cast<size_t>(node) < globals.size()) {
                lowest = (std::min)(lowest, globals[node][13]);
            }
        }
        return lowest == (std::numeric_limits<float>::max)() ? 0.0f : lowest;
    }

    bool GameAvatar::JointPosition(const std::vector<std::array<float, 16>>& globals, const char* name, Vec3& out) const
    {
        const int node = m_rig.FindNode(name);
        if (node < 0 || static_cast<size_t>(node) >= globals.size()) {
            return false;
        }
        out = Vec3{ globals[node][12], globals[node][13], globals[node][14] };
        return true;
    }

    void GameAvatar::ComputeWalkGlobals(float phase, float walk, std::vector<std::array<float, 16>>& out) const
    {
        const float swing = std::sin(2.0f * PI * phase);
        const float forward = std::cos(2.0f * PI * phase);   // > 0 while the left thigh moves forward
        std::vector<JointRotation> rotations;
        const auto add = [&](int node, float x, float y, float z, float degrees) {
            if (node >= 0 && degrees != 0.0f) {
                rotations.push_back(JointRotation{ node, { x, y, z }, degrees * DEG });
            }
        };
        add(m_joints.spine, 1.0f, 0.0f, 0.0f, -SPINE_LEAN * walk);
        for (int s = 0; s < 2; ++s) {
            const float side = s == 0 ? 1.0f : -1.0f;   // the right side runs half a cycle behind
            add(m_joints.upperLeg[s], 1.0f, 0.0f, 0.0f, THIGH_SWING * walk * swing * side);
            add(m_joints.lowerLeg[s], 1.0f, 0.0f, 0.0f, -walk * (KNEE_BASE + KNEE_SWING * (std::max)(0.0f, forward * side)));
            // Same joint: lowered first, then swung about X (list order).
            add(m_joints.upperArm[s], 0.0f, 0.0f, 1.0f, m_joints.armDownSign[s] * ARM_DOWN);
            add(m_joints.upperArm[s], 1.0f, 0.0f, 0.0f, -ARM_SWING * walk * swing * side);
            add(m_joints.lowerArm[s], 1.0f, 0.0f, 0.0f, ELBOW_BASE + ELBOW_WALK * walk);
        }
        ComputePosedGlobals(m_rig, rotations, out);
        const float drop = LowestFoot(out) - m_bindFootHeight;
        for (std::array<float, 16>& m : out) {
            m[13] -= drop;
        }
    }

    bool GameAvatar::Pose(const Vec3& position, float yaw, float phase, float walk, std::string& error)
    {
        if (!Loaded()) {
            error = "avatar not loaded";
            return false;
        }
        ComputeWalkGlobals(phase, walk, m_globals);
        // The model faces -Z; turned by yaw + pi it faces CharacterMovement's (sin yaw, 0, cos yaw).
        // x' = c x + s z, z' = -s x + c z on the axis rows 0..2 and the position row 3, then moved.
        const float c = std::cos(yaw + PI);
        const float s = std::sin(yaw + PI);
        for (std::array<float, 16>& m : m_globals) {
            for (int row = 0; row < 4; ++row) {
                float* r = m.data() + row * 4;
                const float x = r[0];
                const float z = r[2];
                r[0] = c * x + s * z;
                r[2] = -s * x + c * z;
            }
            m[12] += position.x;
            m[13] += position.y;
            m[14] += position.z;
        }
        const auto start = std::chrono::steady_clock::now();
        const bool ok = SkinAllPrimitives(m_rig, m_bind, m_globals, m_skinned, error);
        m_skinMs = Common::Performance::MillisecondsSince(start);
        return ok;
    }

    void GameAvatar::GatherPosed(std::vector<float>& positions, std::vector<float>& normals) const
    {
        positions.clear();
        normals.clear();
        for (size_t i = 0; i < m_bind.size(); ++i) {
            const size_t count = m_bind[i].mesh.vertices.size();
            for (size_t v = 0; v < count; ++v) {
                const Application::Meshes::Vertex& vertex = m_skinned[i].vertices[v];
                positions.insert(positions.end(), vertex.position, vertex.position + 3);
                normals.insert(normals.end(), vertex.normal, vertex.normal + 3);
            }
        }
    }

    bool GameAvatar::SetMeshVisible(ApplicationCore& app, bool visible, std::string& error)
    {
        if (!visible) {
            if (m_model) {
                app.DeleteObject(m_model);
                m_model = nullptr;
                app.InvalidateRenderObjects();
            }
            return true;
        }
        if (m_model) {
            return true;
        }
        if (!Loaded()) {
            error = "avatar not loaded";
            return false;
        }
        m_model = app.CreateStaticModel();
        if (!m_model) {
            error = "model creation failed";
            return false;
        }
        for (size_t i = 0; i < m_skinned.size(); ++i) {
            // No emission, as CinemaMotionActor (VRoid's MToon emissive made the hair glow under bloom).
            SurfaceMaterial material = m_bind[i].material;
            material.emissive[0] = material.emissive[1] = material.emissive[2] = 0.0f;
            m_model->AddStaticMesh(m_skinned[i], material, m_bind[i].texturePath);
            m_model->SetDynamicVertices(i, true);
        }
        m_meshIndex.assign(m_skinned.size(), SIZE_MAX);
        m_found = 0;
        app.InvalidateRenderObjects();
        return true;
    }

    void GameAvatar::Push(ApplicationCore& app)
    {
        if (m_model) {
            // scene.load or the editor may have deleted the model.
            const std::vector<StaticModel*> models = app.GetStaticModels();
            if (std::find(models.begin(), models.end(), m_model) == models.end()) {
                m_model = nullptr;
            }
        }
        if (m_model) {
            PushDynamicMeshes(app, m_skinned, m_meshIndex, m_found, m_duplicates);
        }
    }
}
