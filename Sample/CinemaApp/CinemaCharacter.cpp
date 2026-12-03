#include "CinemaCharacter.h"

#include "ApplicationCore.h"
#include "ApplicationResourcePaths.h"
#include "CinemaBeach.h"
#include "Loader/ModelLoader.h"
#include "Object/StaticModel.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>

namespace SasamiEngine::Application
{
    namespace
    {
        constexpr const char* AVATAR_PATH = "Models/VRoidAvatarSampleD/AvatarSample_D.glb";

        // Turns the model about +Y so its forward (-Z) points along (s, -c) = facing.
        void RotateXZ(float c, float s, float* v)
        {
            const float x = v[0];
            const float z = v[2];
            v[0] = c * x - s * z;
            v[2] = s * x + c * z;
        }
    }

    bool CinemaCharacter::Build(ApplicationCore& app, const Placement& placement, const SitPoseParams& pose,
                                std::string& error)
    {
        const std::string path = ApplicationResourcePaths::ResolveAssetPathString(AVATAR_PATH);
        if (!m_rigLoaded)
        {
            if (!ReadGltfSkinRig(path, m_rig, error))
            {
                error = "rig: " + error;
                return false;
            }
            m_rigLoaded = true;
        }

        const auto start = std::chrono::steady_clock::now();
        std::vector<LoadedStaticMesh> meshes;
        if (!LoadStaticModelUncached(path, StaticModelFormat::Gltf, 1.0f, meshes))
        {
            error = "load failed " + path;
            return false;
        }
        if (meshes.size() != m_rig.primitives.size())
        {
            error = "primitive count mismatch " + std::to_string(meshes.size()) + " vs "
                + std::to_string(m_rig.primitives.size());
            return false;
        }

        std::vector<JointRotation> rotations;
        if (!BuildSitPose(m_rig, pose, rotations, error))
        {
            return false;
        }
        std::vector<std::array<float, 16>> globals;
        ComputePosedGlobals(m_rig, rotations, globals);
        for (size_t i = 0; i < meshes.size(); ++i)
        {
            // Skinned vertices end up in model space; the mesh node transform (identity here) is ignored.
            if (!SkinPrimitiveToPose(m_rig, i, globals, meshes[i].mesh, error))
            {
                error = "skin " + std::to_string(i) + ": " + error;
                return false;
            }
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
        const float s = dx;
        const float c = -dz;

        const int leftHip = m_rig.FindNode("J_Bip_L_UpperLeg");
        const int rightHip = m_rig.FindNode("J_Bip_R_UpperLeg");
        float anchor[3] = { 0.0f, 0.0f, 0.0f };
        for (int k = 0; k < 3; ++k)
        {
            anchor[k] = 0.5f * (globals[leftHip][12 + k] + globals[rightHip][12 + k]);
        }
        RotateXZ(c, s, anchor);
        const float t[3] = {
            placement.seatTop[0] - anchor[0],
            placement.seatTop[1] + placement.thighClearance - anchor[1],
            placement.seatTop[2] - anchor[2],
        };

        // Lowest point near the feet against the sand, to see whether the feet float or sink.
        const float feetX = placement.seatTop[0] + 0.4f * dx;
        const float feetZ = placement.seatTop[2] + 0.4f * dz;
        float footGap = (std::numeric_limits<float>::max)();
        size_t triangles = 0;
        for (LoadedStaticMesh& loaded : meshes)
        {
            for (Vertex& v : loaded.mesh.vertices)
            {
                RotateXZ(c, s, v.position);
                RotateXZ(c, s, v.normal);
                const float wx = v.position[0] + t[0];
                const float wz = v.position[2] + t[2];
                if ((wx - feetX) * (wx - feetX) + (wz - feetZ) * (wz - feetZ) < 0.25f * 0.25f)
                {
                    footGap = (std::min)(footGap, v.position[1] + t[1] - Sample::Cinema::CinemaSeaBedHeight(wx, wz));
                }
            }
            triangles += loaded.mesh.indices.size() / 3;
        }

        Remove(app);
        m_model = app.CreateStaticModel();
        if (!m_model)
        {
            error = "model creation failed";
            return false;
        }
        for (LoadedStaticMesh& loaded : meshes)
        {
            // VRoid exports MToon's emissive (the hair carries 0.26,0.28,0.41 and an emissive
            // texture) into glTF emissiveFactor. Under the PBR lighting and bloom of this scene that
            // made the hair glow, so the character is drawn without emission.
            SurfaceMaterial material = loaded.material;
            material.emissive[0] = 0.0f;
            material.emissive[1] = 0.0f;
            material.emissive[2] = 0.0f;
            m_model->AddStaticMesh(std::move(loaded.mesh), material, loaded.texturePath);
        }
        m_model->SetTranslation(t[0], t[1], t[2]);
        app.InvalidateRenderObjects();

        m_meshes = meshes.size();
        m_triangles = triangles;
        m_footGap = footGap == (std::numeric_limits<float>::max)() ? 0.0f : footGap;
        m_bakeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return true;
    }

    void CinemaCharacter::Remove(ApplicationCore& app)
    {
        if (m_model)
        {
            app.DeleteObject(m_model);
            m_model = nullptr;
            app.InvalidateRenderObjects();
        }
    }

    std::string CinemaCharacter::Status() const
    {
        char line[160];
        std::snprintf(line, sizeof(line), "shown=%d meshes=%zu tris=%zu joints=%zu bakeMs=%.1f footGap=%.3f",
            m_model ? 1 : 0, m_meshes, m_triangles, m_rig.skins.empty() ? size_t(0) : m_rig.skins[0].joints.size(),
            m_bakeMs, m_footGap);
        return line;
    }
}
