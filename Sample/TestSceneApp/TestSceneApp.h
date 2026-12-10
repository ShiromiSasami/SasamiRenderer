#pragma once

#include "IApplication.h"
#include "Object/Camera.h"
#include "Component/MeshComponent.h"
#include "Application/RenderTypes/Materials.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application { class StaticModel; class SkinnedModel; }

namespace SasamiEngine::Sample::TestScene
{
    enum class Scene { Materials, NormalMap, Skinned };

    // Fixed scenes for image diffs, switched with `testscene.show` (one visible at a time, all at the origin
    // over the same floor; the camera pose is set by the command, so a capture is repeatable):
    //   materials  5 x 5 spheres, roughness 0.05 .. 1 left to right, metallic 0 .. 1 bottom to top
    //   normalmap  the normal-mapped Stanford bunny seen from dist= metres (default 0.35): the close range at
    //              which the 2026-09-23 PerturbNormal threshold bug dropped the normal map (README.md)
    //   skinned    the Fox, frozen at t = 0 of clip 0, with a generated checker AO texture (ao=0 removes it)
    class TestSceneApp : public IApplication
    {
    public:
        void OnInit(ApplicationCore& app) override;
        void OnUpdate(ApplicationCore& app, float deltaTime) override;
        void OnRender(ApplicationCore& app) override;
        void OnShutdown(ApplicationCore& app) override;

    private:
        void BuildMaterialGrid(ApplicationCore& app);
        void LoadBunny(ApplicationCore& app);
        void LoadFox(ApplicationCore& app);
        void RegisterCommands(ApplicationCore& app);
        // Shows one scene, hides the others and poses the camera. distance <= 0 picks the scene's default.
        std::string Show(ApplicationCore& app, Scene scene, float distance, bool normalMap, bool ao);
        void PoseCamera(ApplicationCore& app, float x, float y, float z, float yaw, float pitch);
        // A runtime scene.load destroys every object the pointers below point at: drop them (PBRApp does the same).
        void ReleaseReplacedSceneObjects(ApplicationCore& app);
        std::string StatusLine() const;

        Camera* m_camera = nullptr;
        uint64_t m_sceneGeneration = 0;
        std::vector<StaticModel*> m_gridSpheres;
        StaticModel* m_bunny = nullptr;
        SkinnedModel* m_fox = nullptr;
        // The bunny's normal maps as loaded: `normal=0` clears them, `normal=1` puts these back.
        std::vector<std::shared_ptr<const CpuTextureRgba8>> m_bunnyNormalTextures;
        std::vector<SurfaceMaterial> m_foxMaterials;   // as loaded; ao=1 sets occlusionStrength 1 on a copy
        std::shared_ptr<const CpuTextureRgba8> m_aoChecker;
        float m_bunnyMin[3] = {};
        float m_bunnyMax[3] = {};
        float m_foxMin[3] = {};
        float m_foxMax[3] = {};

        Scene m_scene = Scene::Materials;
        float m_distance = 0.0f;
        bool m_normalMap = true;
        bool m_ao = true;
        float m_cameraPose[5] = {};   // x, y, z, yaw, pitch of the last PoseCamera
    };
}
