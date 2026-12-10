#pragma once

#include <memory>
#include <string>
#include <vector>

#include "Application/Component/IComponent.h"
#include "Renderer/Animation/CharacterAnimator.h"
#include "Renderer/Scene/AnimationController.h"
#include "Renderer/Scene/RenderProxy.h"
#include "Renderer/Scene/SurfaceMaterial.h"
#include "Renderer/Structures/Mesh.h"

namespace SasamiEngine::inline Application
{
    class SkinnedMeshComponent : public IComponent
    {
    public:
        enum class ModelFormat
        {
            Gltf,
        };

        bool LoadModel(const std::string& assetPath, ModelFormat format = ModelFormat::Gltf);
        std::vector<SkinnedRenderProxy> BuildRenderProxies();
        void UpdateAnimation(float deltaTime);
        void PlayAnimation(int animationIndex, bool loop = true);
        bool HasAnimation() const;
        int CurrentAnimation() const;
        void SetTranslation(float x, float y, float z);
        void SetUniformScale(float scale);
        // Row-major, row-vector component transform (translation in [12..14]).
        void SetModelMatrix(const float matrix[16]);
        const float* GetModelMatrix() const { return m_model; }

        // Runs Anim::CharacterAnimator instead of the AnimationController: UpdateAnimation steps it and
        // BuildRenderProxies hands its SkinMatrices() to the submitter. The animator starts with no states;
        // the caller adds them (clips from GetAnimationController(), valid until LoadModel/Clear).
        // driveModelMatrix: the model matrix follows ModelToWorld() (root motion moves the model), so it
        // keeps only position, yaw about +Y and the uniform scale (row 0 length); pitch/roll are dropped.
        // Otherwise the model matrix stays as set; with root motion on, the animator still strips the
        // root travel from the pose and adds it to its own Position(), so the body runs in place.
        // While enabled, PlayAnimation / CurrentAnimation still act on the AnimationController, which is
        // no longer drawn. False when no skeleton is loaded.
        bool EnableCharacterAnimator(bool driveModelMatrix = true);
        void DisableCharacterAnimator();
        Renderer::Anim::CharacterAnimator* GetCharacterAnimator() { return m_characterAnimator.get(); }
        bool CharacterAnimatorDrivesModel() const { return m_animatorDrivesModel; }
        const AnimationController& GetAnimationController() const { return m_animationController; }
        const Skeleton* GetSkeleton() const { return m_skeleton.get(); }
        // Axis-aligned bounds of the bind-pose vertices in component space (before GetModelMatrix).
        // Animation is ignored, so a posed character can stick out of them. False when empty.
        bool ComputeLocalBounds(float outMin[3], float outMax[3]) const;
        const std::string& GetAssetPath() const { return m_debugAssetPath; }
        size_t GetMeshCount() const { return m_meshes.size(); }
        // Per primitive, like MeshComponent. Skinned proxies are rebuilt every frame, so no
        // InvalidateRenderObjects() is needed. False / nullptr when out of range.
        bool SetMaterial(size_t meshIndex, const SurfaceMaterial& material);
        const SurfaceMaterial* GetMaterial(size_t meshIndex) const;
        // Ambient occlusion texture (red channel, glTF occlusionTexture); nullptr clears it. Drawn with the
        // material's occlusionStrength. False when out of range.
        bool SetOcclusionTexture(size_t meshIndex, std::shared_ptr<const CpuTextureRgba8> texture);
        void Clear();

    private:
        struct SkinnedMeshSource
        {
            std::shared_ptr<const SkinnedMesh> mesh;
            uint64_t meshId = 0;
            std::shared_ptr<const CpuTextureRgba8> albedoTexture;
            std::shared_ptr<const CpuTextureRgba8> occlusionTexture;
            std::shared_ptr<const CpuTextureRgba8> normalTexture;
            std::shared_ptr<const CpuTextureRgba8> emissiveTexture;
            SurfaceMaterial material;
            bool transparent = false;
        };

        std::vector<SkinnedMeshSource> m_meshes;
        std::shared_ptr<Skeleton> m_skeleton;
        AnimationController m_animationController;
        // Holds pointers into m_skeleton and m_animationController's clips: reset before either changes.
        std::unique_ptr<Renderer::Anim::CharacterAnimator> m_characterAnimator;
        bool m_animatorDrivesModel = true;
        std::string m_debugAssetPath;
        float m_model[16] = {
            1,0,0,0,
            0,1,0,0,
            0,0,1,0,
            0,0,0,1,
        };
    };
}
