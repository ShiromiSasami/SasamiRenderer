#pragma once

#include <cassert>
#include <cstdint>

#include "Object/SObject.h"
#include "Component/MeshComponent.h"

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    class StaticModel : public SObject
    {
    public:
        StaticModel() { AddComponent<MeshComponent>(); }

        using ModelFormat = MeshComponent::ModelFormat;

        struct BoxDesc
        {
            float width = 1.0f;
            float height = 1.0f;
            float depth = 1.0f;
            SurfaceMaterial material{};
            std::string albedoTexturePath;
            std::string occlusionTexturePath;
        };

        struct SphereDesc
        {
            float radius = 0.5f;
            uint32_t slices = 32u;
            uint32_t stacks = 16u;
            SurfaceMaterial material{};
            std::string albedoTexturePath;
            std::string occlusionTexturePath;
        };

        bool LoadModel(const std::string& assetPath, ModelFormat format, float uniformScale = 1.0f);

        // Queues the load on the app's AsyncAssetLoadService; CPU parse/decode happens on
        // a JobSystem worker and the meshes appear (objectsDirty) when adoption completes.
        // Poll GetLoadState() for Loading/Ready/Failed.
        bool LoadModelAsync(ApplicationCore& app, const std::string& assetPath,
                            ModelFormat format, float uniformScale = 1.0f);
        MeshComponent::MeshLoadState GetLoadState() const;
        std::vector<RenderProxy> BuildRenderProxies() const;
        void AddStaticMesh(Mesh mesh,
                           const std::string& albedoTexturePath = "",
                           const std::string& occlusionTexturePath = "");
        void AddStaticMesh(Mesh mesh,
                           const SurfaceMaterial& material,
                           const std::string& albedoTexturePath = "",
                           const std::string& occlusionTexturePath = "");
        void AddBox(const BoxDesc& desc = {});
        void AddSphere(const SphereDesc& desc = {});
        bool SetMaterial(size_t meshIndex, const SurfaceMaterial& material);
        const SurfaceMaterial* GetMaterial(size_t meshIndex) const;
        bool SetDynamicVertices(size_t meshIndex, bool dynamic);
        bool SetEmissiveTexture(size_t meshIndex, std::shared_ptr<const CpuTextureRgba8> texture);
        void ClearModel();
        void SetTranslation(float x, float y, float z);

        const std::string& GetModelPath() const    { return MeshComponentRef().GetAssetPath(); }
        ModelFormat GetModelFormat() const          { return MeshComponentRef().GetLoadedFormat(); }
        float GetModelUniformScale() const          { return MeshComponentRef().GetLoadedUniformScale(); }
        Vector3 GetModelTranslation() const         { return MeshComponentRef().GetTranslation(); }

        using InstanceTransform = MeshComponent::InstanceTransform;
        void SetInstanceTransforms(std::vector<InstanceTransform> transforms)
        {
            MeshComponentRef().SetInstanceTransforms(std::move(transforms));
        }
        const std::vector<InstanceTransform>& GetInstanceTransforms() const
        {
            return MeshComponentRef().GetInstanceTransforms();
        }

        MeshComponent& MeshComponentRef()
        {
            MeshComponent* component = GetComponent<MeshComponent>();
            assert(component && "StaticModel requires MeshComponent.");
            return *component;
        }
        const MeshComponent& MeshComponentRef() const
        {
            const MeshComponent* component = GetComponent<MeshComponent>();
            assert(component && "StaticModel requires MeshComponent.");
            return *component;
        }
    };
}
namespace SasamiEngine { using namespace Application; }
