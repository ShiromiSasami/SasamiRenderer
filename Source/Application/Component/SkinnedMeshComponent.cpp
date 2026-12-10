#include "Component/SkinnedMeshComponent.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <utility>

#include "ApplicationResourcePaths.h"
#include "Component/CpuTextureLoader.h"
import Sasami.Common;
#include "Loader/ModelLoader.h"

namespace SasamiEngine::inline Application
{
    namespace
    {
        // Inverse of CharacterAnimator::ModelToWorld for the parts it can hold: translation, yaw of the
        // +Z row about +Y (QuatYaw's atan2(x, z)) and the length of the +X row as the uniform scale.
        void SyncAnimatorTransform(Renderer::Anim::CharacterAnimator& animator, const float model[16])
        {
            const float yaw = (model[8] * model[8] + model[10] * model[10] < 1e-12f)
                ? animator.Yaw()
                : std::atan2(model[8], model[10]);
            const float scale = std::sqrt(model[0] * model[0] + model[1] * model[1] + model[2] * model[2]);
            animator.SetWorldTransform({ model[12], model[13], model[14] }, yaw, scale > 0.0f ? scale : 1.0f);
        }
    }

    bool SkinnedMeshComponent::LoadModel(const std::string& assetPath, ModelFormat format)
    {
        Clear();
        if (format != ModelFormat::Gltf) {
            return false;
        }

        const std::string fullPath = ApplicationResourcePaths::ResolveAssetPathString(assetPath);
        SkinnedModelData modelData;
        if (!LoadGLTFSkinned(fullPath, modelData)) {
            return false;
        }

        m_skeleton = std::make_shared<Skeleton>(modelData.skeleton);
        m_animationController.SetSkeleton(m_skeleton);
        for (auto& animation : modelData.animations) {
            m_animationController.AddAnimation(std::move(animation));
        }
        if (!modelData.animations.empty()) {
            m_animationController.PlayAnimation(0, true);
            m_animationController.Update(0.0f);
        }

        static std::atomic<uint64_t> sNextSkinnedMeshId{ 1 };

        m_meshes.reserve(modelData.meshes.size());
        for (size_t i = 0; i < modelData.meshes.size(); ++i) {
            SkinnedMeshSource source;
            source.mesh = std::make_shared<const SkinnedMesh>(std::move(modelData.meshes[i]));
            source.meshId = sNextSkinnedMeshId.fetch_add(1, std::memory_order_relaxed);
            if (i < modelData.albedoTexturePaths.size()) {
                source.albedoTexture = LoadCpuTextureFromPath(modelData.albedoTexturePaths[i]);
            }
            if (i < modelData.occlusionTexturePaths.size()) {
                source.occlusionTexture = LoadCpuTextureFromPath(modelData.occlusionTexturePaths[i]);
            }
            if (i < modelData.normalTexturePaths.size()) {
                source.normalTexture = LoadCpuTextureFromPath(modelData.normalTexturePaths[i]);
            }
            if (i < modelData.emissiveTexturePaths.size()) {
                source.emissiveTexture = LoadCpuTextureFromPath(modelData.emissiveTexturePaths[i]);
            }
            if (i < modelData.materials.size()) {
                source.material = modelData.materials[i];
            }
            source.transparent = IsTransparentMaterial(source.material);
            m_meshes.push_back(std::move(source));
        }

        m_debugAssetPath = assetPath;
        return !m_meshes.empty() && m_skeleton && m_skeleton->boneCount > 0;
    }

    std::vector<SkinnedRenderProxy> SkinnedMeshComponent::BuildRenderProxies()
    {
        std::vector<SkinnedRenderProxy> proxies;
        proxies.reserve(m_meshes.size());

        for (const auto& source : m_meshes) {
            SkinnedRenderProxy proxy;
            proxy.mesh = source.mesh;
            proxy.meshId = source.meshId;
            proxy.animController = &m_animationController;
            if (m_characterAnimator) {
                proxy.boneMatrices = m_characterAnimator->SkinMatrices();
            }
            proxy.albedoTexture = source.albedoTexture;
            proxy.occlusionTexture = source.occlusionTexture;
            proxy.normalTexture = source.normalTexture;
            proxy.emissiveTexture = source.emissiveTexture;
            proxy.material = source.material;
            proxy.transparent = source.transparent;
            for (int i = 0; i < 16; ++i) {
                proxy.model[i] = m_model[i];
            }
            proxies.push_back(std::move(proxy));
        }

        return proxies;
    }

    void SkinnedMeshComponent::UpdateAnimation(float deltaTime)
    {
        if (!m_characterAnimator) {
            m_animationController.Update(deltaTime);
            return;
        }
        m_characterAnimator->Update(deltaTime);
        if (m_animatorDrivesModel) {
            const Renderer::Anim::Mat4 world = m_characterAnimator->ModelToWorld();
            // Anim::Mat4 keeps the translation in m[12..14] like m_model (row-major, row vectors): same bytes.
            for (int i = 0; i < 16; ++i) {
                m_model[i] = world.m[i];
            }
        }
    }

    bool SkinnedMeshComponent::EnableCharacterAnimator(bool driveModelMatrix)
    {
        if (!m_skeleton || m_skeleton->boneCount == 0) {
            return false;
        }
        m_characterAnimator = std::make_unique<Renderer::Anim::CharacterAnimator>();
        m_characterAnimator->Initialize(m_skeleton.get());
        m_animatorDrivesModel = driveModelMatrix;
        SyncAnimatorTransform(*m_characterAnimator, m_model);
        return true;
    }

    void SkinnedMeshComponent::DisableCharacterAnimator()
    {
        m_characterAnimator.reset();
    }

    void SkinnedMeshComponent::SetModelMatrix(const float matrix[16])
    {
        for (int i = 0; i < 16; ++i) {
            m_model[i] = matrix[i];
        }
        if (m_characterAnimator) {
            SyncAnimatorTransform(*m_characterAnimator, m_model);
        }
    }

    void SkinnedMeshComponent::PlayAnimation(int animationIndex, bool loop)
    {
        m_animationController.PlayAnimation(animationIndex, loop);
        m_animationController.Update(0.0f);
    }

    bool SkinnedMeshComponent::HasAnimation() const
    {
        return m_animationController.HasAnimations();
    }

    int SkinnedMeshComponent::CurrentAnimation() const
    {
        return m_animationController.CurrentAnimation();
    }

    void SkinnedMeshComponent::SetTranslation(float x, float y, float z)
    {
        m_model[12] = x;
        m_model[13] = y;
        m_model[14] = z;
        if (m_characterAnimator) {
            SyncAnimatorTransform(*m_characterAnimator, m_model);
        }
    }

    void SkinnedMeshComponent::SetUniformScale(float scale)
    {
        m_model[0]  = scale;
        m_model[5]  = scale;
        m_model[10] = scale;
        if (m_characterAnimator) {
            SyncAnimatorTransform(*m_characterAnimator, m_model);
        }
    }

    bool SkinnedMeshComponent::SetMaterial(size_t meshIndex, const SurfaceMaterial& material)
    {
        if (meshIndex >= m_meshes.size()) {
            return false;
        }
        m_meshes[meshIndex].material = material;
        m_meshes[meshIndex].transparent = IsTransparentMaterial(material);
        return true;
    }

    const SurfaceMaterial* SkinnedMeshComponent::GetMaterial(size_t meshIndex) const
    {
        return meshIndex < m_meshes.size() ? &m_meshes[meshIndex].material : nullptr;
    }

    bool SkinnedMeshComponent::SetOcclusionTexture(size_t meshIndex, std::shared_ptr<const CpuTextureRgba8> texture)
    {
        if (meshIndex >= m_meshes.size()) {
            return false;
        }
        m_meshes[meshIndex].occlusionTexture = std::move(texture);
        return true;
    }

    void SkinnedMeshComponent::Clear()
    {
        m_characterAnimator.reset();
        m_meshes.clear();
        m_skeleton.reset();
        m_animationController = AnimationController{};
        m_debugAssetPath.clear();
        Math::Identity4x4(m_model);
    }

    bool SkinnedMeshComponent::ComputeLocalBounds(float outMin[3], float outMax[3]) const
    {
        bool any = false;
        for (const auto& src : m_meshes) {
            for (const auto& vertex : src.mesh->vertices) {
                for (int axis = 0; axis < 3; ++axis) {
                    const float value = vertex.position[axis];
                    outMin[axis] = any ? (std::min)(outMin[axis], value) : value;
                    outMax[axis] = any ? (std::max)(outMax[axis], value) : value;
                }
                any = true;
            }
        }
        return any;
    }
}
