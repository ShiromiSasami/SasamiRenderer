#include "ToonCharacter.h"

#include "ApplicationCore.h"
#include "Object/StaticModel.h"
#include "Renderer/Scene/SurfaceMaterial.h"
#include "Foundation/Tools/DebugOutput.h"

#include <algorithm>
#include <cstdio>

namespace SasamiEngine::Sample::Toon
{
    namespace
    {
        constexpr const char* AVATAR_PATH = "Models/VRoidAvatarSampleD/AvatarSample_D.glb";
        // VRoid AvatarSample_D hair primitives (the range `toon.hair mesh=18..64` was tuned on).
        constexpr size_t HAIR_FIRST_MESH = 18;
        constexpr size_t HAIR_LAST_MESH = 64;
    }

    bool ToonCharacter::Spawn(ApplicationCore& app, float x, float y, float z)
    {
        m_model = app.CreateStaticModel();
        if (!m_model) {
            DebugLog("ToonCharacter: model creation failed.\n");
            return false;
        }
        // Applied once the load is Ready: adopting the async meshes resets the model transform.
        m_position[0] = x;
        m_position[1] = y;
        m_position[2] = z;
        if (!m_model->LoadModelAsync(app, AVATAR_PATH, MeshComponent::ModelFormat::Gltf, 1.0f)) {
            DebugLog("ToonCharacter: async load request failed.\n");
            app.DeleteObject(m_model);
            m_model = nullptr;
            return false;
        }
        m_materialsApplied = false;
        return true;
    }

    void ToonCharacter::Tick(ApplicationCore& app)
    {
        if (!m_model || m_materialsApplied) {
            return;
        }
        // scene.load / ClearObjects delete the model behind our back.
        const std::vector<StaticModel*> models = app.GetStaticModels();
        if (std::find(models.begin(), models.end(), m_model) == models.end()) {
            m_model = nullptr;
            return;
        }
        const MeshComponent::MeshLoadState state = m_model->GetLoadState();
        if (state == MeshComponent::MeshLoadState::Failed) {
            DebugLog("ToonCharacter: avatar load failed.\n");
            m_model = nullptr;
            return;
        }
        if (state == MeshComponent::MeshLoadState::Ready) {
            // The VRoid T-pose faces -Z, i.e. towards the sample camera, so no rotation is needed.
            m_model->SetTranslation(m_position[0], m_position[1], m_position[2]);
            ApplyToonMaterials(app);
        }
    }

    void ToonCharacter::ApplyToonMaterials(ApplicationCore& app)
    {
        size_t meshIndex = 0;
        for (;; ++meshIndex) {
            const SurfaceMaterial* current = m_model->GetMaterial(meshIndex);
            if (!current) {
                break;
            }
            SurfaceMaterial material = *current;
            material.shadingModel = ShadingModel::Toon;
            // VRoid writes MToon's emissive into glTF emissiveFactor (the hair glows otherwise).
            material.emissive[0] = 0.0f;
            material.emissive[1] = 0.0f;
            material.emissive[2] = 0.0f;
            material.toonHair = meshIndex >= HAIR_FIRST_MESH && meshIndex <= HAIR_LAST_MESH;
            m_model->SetMaterial(meshIndex, material);
        }
        m_meshCount = meshIndex;
        m_materialsApplied = true;
        // SetMaterial only edits the component; proxies are rebuilt on the next sync.
        app.InvalidateRenderObjects();
        char line[96];
        std::snprintf(line, sizeof(line), "ToonCharacter: toon materials applied to %zu meshes.\n", m_meshCount);
        DebugLog(line);
    }
}
