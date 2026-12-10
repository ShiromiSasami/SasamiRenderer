#include "TestSceneApp.h"
#include "ApplicationCore.h"
#include "ApplicationEntryPoint.h"
#include "Light/DefaultSunLight.h"
#include "Object/StaticModel.h"
#include "Object/SkinnedModel.h"
#include "Object/SampleFloorBox.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
import Sasami.Common;

#include <algorithm>
#include <cstdio>
#include <map>
#include <optional>

namespace SasamiEngine::Sample::TestScene
{
    namespace
    {
        constexpr const char* BUNNY_PATH = "Models/stanford_bunny_pbr/scene.gltf";
        constexpr float BUNNY_SCALE = 0.01f;   // as in PBRApp
        constexpr const char* FOX_PATH = "Models/Fox/Fox.gltf";
        constexpr float FOX_SCALE = 0.02f;     // authored in centimetres; as in PBRApp

        constexpr int GRID = 5;
        constexpr float GRID_SPACING = 0.9f;
        constexpr float GRID_BOTTOM = 0.6f;    // centre height of the lowest row
        constexpr float SPHERE_RADIUS = 0.38f;

        constexpr float MATERIALS_DEFAULT_DISTANCE = 5.2f;
        constexpr float NORMALMAP_DEFAULT_DISTANCE = 0.35f;
        constexpr float SKINNED_DISTANCE_PER_SIZE = 1.2f;   // default: this times the larger of height / length
        constexpr float MIN_DISTANCE = 0.1f;   // the camera's near clip is 0.05
        constexpr float MAX_DISTANCE = 50.0f;
        constexpr float HALF_PI = 1.57079633f;

        // Above any id CpuTexturePathCache hands out (1, 2, 3...), like IsoSurfaceSceneMeshes' flame texture.
        constexpr uint64_t AO_CHECKER_TEXTURE_ID = 0x7F1A3E0000000101ull;
        constexpr uint32_t AO_CHECKER_SIZE = 256;
        constexpr uint32_t AO_CHECKER_CELLS = 8;
        constexpr uint8_t AO_CHECKER_DARK = 38;   // 0.15

        SurfaceMaterial MakeMaterial(float r, float g, float b, float roughness, float metallic)
        {
            SurfaceMaterial material{};
            material.baseColor[0] = r;
            material.baseColor[1] = g;
            material.baseColor[2] = b;
            material.baseColor[3] = 1.0f;
            material.roughness = roughness;
            material.metallic = metallic;
            material.reflectionStrength = Math::DefaultReflectionStrength(roughness, metallic);
            material.occlusionStrength = 1.0f;
            return material;
        }

        // Red: AO checker 1.0 / 0.15. Green and blue stay 1, so a metallic-roughness read of the slot changes nothing.
        std::shared_ptr<const CpuTextureRgba8> MakeAoChecker()
        {
            auto texture = std::make_shared<CpuTextureRgba8>();
            texture->id = AO_CHECKER_TEXTURE_ID;
            texture->width = AO_CHECKER_SIZE;
            texture->height = AO_CHECKER_SIZE;
            texture->pixels.resize(size_t(AO_CHECKER_SIZE) * AO_CHECKER_SIZE * 4);
            const uint32_t cell = AO_CHECKER_SIZE / AO_CHECKER_CELLS;
            for (uint32_t y = 0; y < AO_CHECKER_SIZE; ++y) {
                for (uint32_t x = 0; x < AO_CHECKER_SIZE; ++x) {
                    uint8_t* p = &texture->pixels[(size_t(y) * AO_CHECKER_SIZE + x) * 4];
                    p[0] = ((x / cell + y / cell) % 2 == 0) ? 255 : AO_CHECKER_DARK;
                    p[1] = 255;
                    p[2] = 255;
                    p[3] = 255;
                }
            }
            return texture;
        }

        const char* SceneName(Scene scene)
        {
            switch (scene) {
            case Scene::Materials: return "materials";
            case Scene::NormalMap: return "normalmap";
            case Scene::Skinned:   return "skinned";
            }
            return "?";
        }

        std::optional<Scene> ParseScene(const std::string& text)
        {
            for (Scene scene : { Scene::Materials, Scene::NormalMap, Scene::Skinned }) {
                if (text == SceneName(scene)) {
                    return scene;
                }
            }
            return std::nullopt;
        }

        std::optional<bool> ParseBit(const std::string& text)
        {
            if (text == "0") return false;
            if (text == "1") return true;
            return std::nullopt;
        }

        // Moves the model so its bounds sit centred on x / z with the bottom on y = 0, and turns min / max into
        // those world bounds. scale is the model matrix scale the bounds do not include yet.
        void CenterOnFloor(float min[3], float max[3], float scale, float outTranslation[3])
        {
            outTranslation[0] = -0.5f * (min[0] + max[0]) * scale;
            outTranslation[1] = -min[1] * scale;
            outTranslation[2] = -0.5f * (min[2] + max[2]) * scale;
            for (int axis = 0; axis < 3; ++axis) {
                min[axis] = min[axis] * scale + outTranslation[axis];
                max[axis] = max[axis] * scale + outTranslation[axis];
            }
        }
    }

    void TestSceneApp::OnInit(ApplicationCore& app)
    {
        m_camera = app.CreateCameraObject();
        if (!m_camera || !app.SetMainCamera(m_camera)) {
            DebugLog("TestSceneApp: camera setup failed.\n");
            app.RequestQuit();
            return;
        }
        if (app.GetGraphicsRuntime() == GraphicsRuntime::DirectX12) {
            app.UseDefaultRenderNodePreset();
        }
        app.SetDirectionalLight(MakeDefaultSunLight());

        if (StaticModel* floor = app.CreateStaticModel()) {
            AddSampleFloorBox(*floor, MakeMaterial(0.52f, 0.54f, 0.58f, 0.92f, 0.0f));
        }
        BuildMaterialGrid(app);
        LoadBunny(app);
        LoadFox(app);
        m_aoChecker = MakeAoChecker();
        m_sceneGeneration = app.GetSceneGeneration();

        Show(app, Scene::Materials, 0.0f, true, true);
        RegisterCommands(app);

        char line[128];
        std::snprintf(line, sizeof(line), "[TestSceneApp] ready: spheres=%zu bunny=%d fox=%d\n", m_gridSpheres.size(),
                      m_bunny ? 1 : 0, m_fox ? 1 : 0);
        DebugLog(line);
    }

    void TestSceneApp::BuildMaterialGrid(ApplicationCore& app)
    {
        for (int row = 0; row < GRID; ++row) {
            for (int column = 0; column < GRID; ++column) {
                StaticModel* sphere = app.CreateStaticModel();
                if (!sphere) {
                    DebugLog("TestSceneApp: material grid sphere creation failed.\n");
                    return;
                }
                const float roughness = std::max(0.05f, static_cast<float>(column) / (GRID - 1));
                const float metallic = static_cast<float>(row) / (GRID - 1);
                StaticModel::SphereDesc desc{};
                desc.radius = SPHERE_RADIUS;
                desc.slices = 48u;
                desc.stacks = 24u;
                desc.material = MakeMaterial(0.95f, 0.64f, 0.54f, roughness, metallic);
                sphere->AddSphere(desc);
                sphere->SetTranslation((column - GRID / 2) * GRID_SPACING, GRID_BOTTOM + row * GRID_SPACING, 0.0f);
                m_gridSpheres.push_back(sphere);
            }
        }
    }

    void TestSceneApp::LoadBunny(ApplicationCore& app)
    {
        m_bunny = app.CreateStaticModel();
        if (!m_bunny) {
            return;
        }
        MeshComponent& mesh = m_bunny->MeshComponentRef();
        if (!m_bunny->LoadModel(BUNNY_PATH, StaticModel::ModelFormat::Gltf, BUNNY_SCALE) ||
            !mesh.ComputeLocalBounds(m_bunnyMin, m_bunnyMax)) {
            DebugLog("TestSceneApp: bunny load failed: Assets/Models/stanford_bunny_pbr/scene.gltf\n");
            app.DeleteObject(m_bunny);
            m_bunny = nullptr;
            return;
        }
        float translation[3];
        CenterOnFloor(m_bunnyMin, m_bunnyMax, 1.0f, translation);   // the loader already applied BUNNY_SCALE
        m_bunny->SetTranslation(translation[0], translation[1], translation[2]);
        // The asset is alphaMode BLEND, which draws it in the forward transparent pass. The close-range normal
        // map bug was in the G-buffer path (PerturbNormal in GBufferEncode.hlsli), so draw it opaque.
        for (size_t i = 0; i < mesh.GetStaticMeshSources().size(); ++i) {
            SurfaceMaterial material = *mesh.GetMaterial(i);
            material.alphaMode = AlphaMode::Opaque;
            material.baseColor[3] = 1.0f;
            mesh.SetMaterial(i, material);
            m_bunnyNormalTextures.push_back(mesh.GetStaticMeshSources()[i].normalTexture);
        }
    }

    void TestSceneApp::LoadFox(ApplicationCore& app)
    {
        m_fox = app.CreateSkinnedModel();
        if (!m_fox) {
            return;
        }
        SkinnedMeshComponent& mesh = m_fox->SkinnedMeshComponentRef();
        if (!m_fox->LoadModel(FOX_PATH) || !mesh.ComputeLocalBounds(m_foxMin, m_foxMax)) {
            DebugLog("TestSceneApp: fox load failed: Assets/Models/Fox/Fox.gltf\n");
            app.DeleteObject(m_fox);
            m_fox = nullptr;
            return;
        }
        for (size_t i = 0; i < mesh.GetMeshCount(); ++i) {
            m_foxMaterials.push_back(*mesh.GetMaterial(i));
        }
        // Clip 0 at t = 0, and no further animation: every capture sees the same pose.
        m_fox->PlayAnimation(0);
        m_fox->SetUpdateEnabled(false);
        float translation[3];
        CenterOnFloor(m_foxMin, m_foxMax, FOX_SCALE, translation);
        m_fox->SetUniformScale(FOX_SCALE);
        m_fox->SetTranslation(translation[0], translation[1], translation[2]);
    }

    void TestSceneApp::ReleaseReplacedSceneObjects(ApplicationCore& app)
    {
        if (app.GetSceneGeneration() == m_sceneGeneration) {
            return;
        }
        m_sceneGeneration = app.GetSceneGeneration();
        m_camera = app.GetMainCamera();
        m_gridSpheres.clear();
        m_bunny = nullptr;
        m_fox = nullptr;
        m_bunnyNormalTextures.clear();
        m_foxMaterials.clear();
        DebugLog("[TestSceneApp] scene replaced; test scene object pointers released\n");
    }

    void TestSceneApp::PoseCamera(ApplicationCore& app, float x, float y, float z, float yaw, float pitch)
    {
        // The view camera is what gets drawn (the editor's while it shows one); the main camera follows so the
        // pose survives leaving the editor.
        for (Camera* camera : { app.GetViewCamera(), m_camera }) {
            if (camera) {
                camera->SetTarget(x, y, z);
                camera->SetYawPitch(yaw, pitch);
            }
        }
        const float pose[5] = { x, y, z, yaw, pitch };
        std::copy(pose, pose + 5, m_cameraPose);
    }

    std::string TestSceneApp::Show(ApplicationCore& app, Scene scene, float distance, bool normalMap, bool ao)
    {
        ReleaseReplacedSceneObjects(app);
        if (scene == Scene::Materials && m_gridSpheres.size() != size_t(GRID * GRID)) {
            return "ERR material grid incomplete (scene replaced or sphere creation failed)";
        }
        if (scene == Scene::NormalMap && !m_bunny) {
            return "ERR bunny not loaded (Assets/Models/stanford_bunny_pbr/scene.gltf)";
        }
        if (scene == Scene::Skinned && !m_fox) {
            return "ERR fox not loaded (Assets/Models/Fox/Fox.gltf)";
        }

        for (StaticModel* sphere : m_gridSpheres) {
            sphere->SetVisible(scene == Scene::Materials);
        }
        if (m_bunny) {
            m_bunny->SetVisible(scene == Scene::NormalMap);
            for (size_t i = 0; i < m_bunnyNormalTextures.size(); ++i) {
                m_bunny->MeshComponentRef().SetNormalTexture(i, normalMap ? m_bunnyNormalTextures[i] : nullptr);
            }
        }
        m_normalMap = normalMap;
        if (m_fox) {
            m_fox->SetVisible(scene == Scene::Skinned);
            SkinnedMeshComponent& mesh = m_fox->SkinnedMeshComponentRef();
            for (size_t i = 0; i < m_foxMaterials.size(); ++i) {
                SurfaceMaterial material = m_foxMaterials[i];
                if (ao) {
                    material.occlusionStrength = 1.0f;
                }
                mesh.SetMaterial(i, material);
                mesh.SetOcclusionTexture(i, ao ? m_aoChecker : nullptr);
            }
        }
        m_ao = ao;
        app.InvalidateRenderObjects();

        m_scene = scene;
        switch (scene) {
        case Scene::Materials:
            m_distance = distance > 0.0f ? distance : MATERIALS_DEFAULT_DISTANCE;
            PoseCamera(app, 0.0f, GRID_BOTTOM + 0.5f * (GRID - 1) * GRID_SPACING, -m_distance, 0.0f, 0.0f);
            break;
        case Scene::NormalMap: {
            // Looking along +Z at half height; dist= is measured to the surface the centre ray hits.
            m_distance = distance > 0.0f ? distance : NORMALMAP_DEFAULT_DISTANCE;
            const float y = 0.5f * (m_bunnyMin[1] + m_bunnyMax[1]);
            const float origin[3] = { 0.0f, y, m_bunnyMin[2] - 1.0f };
            const float direction[3] = { 0.0f, 0.0f, 1.0f };
            float t = 0.0f;
            const float surfaceZ = m_bunny->MeshComponentRef().IntersectRay(origin, direction,
                                                                            m_bunnyMax[2] - origin[2] + 1.0f, t)
                ? origin[2] + t : m_bunnyMin[2];
            PoseCamera(app, 0.0f, y, surfaceZ - m_distance, 0.0f, 0.0f);
            break;
        }
        case Scene::Skinned: {
            // From +X looking at the side of the body.
            const float size = std::max(m_foxMax[1] - m_foxMin[1], m_foxMax[2] - m_foxMin[2]);
            m_distance = distance > 0.0f ? distance : SKINNED_DISTANCE_PER_SIZE * size;
            PoseCamera(app, m_foxMax[0] + m_distance, 0.5f * (m_foxMin[1] + m_foxMax[1]), 0.0f, -HALF_PI, 0.0f);
            break;
        }
        }
        return StatusLine();
    }

    std::string TestSceneApp::StatusLine() const
    {
        char line[320];
        std::snprintf(line, sizeof(line),
                      "OK scene=%s dist=%.3f normal=%d ao=%d spheres=%zu bunny=%d fox=%d camera=%.3f,%.3f,%.3f "
                      "yaw=%.4f pitch=%.4f",
                      SceneName(m_scene), m_distance, m_normalMap ? 1 : 0, m_ao ? 1 : 0, m_gridSpheres.size(),
                      m_bunny ? 1 : 0, m_fox ? 1 : 0, m_cameraPose[0], m_cameraPose[1], m_cameraPose[2],
                      m_cameraPose[3], m_cameraPose[4]);
        return line;
    }

    void TestSceneApp::RegisterCommands(ApplicationCore& app)
    {
        Debug::DebugCommandRegistry* registry = Tools::GetDebugCommandRegistry(app);
        if (!registry) {
            return;
        }
        registry->Register("testscene.show",
                           "<materials|normalmap|skinned> [dist=<m>] [normal=0|1] [ao=0|1] - show one test scene and "
                           "pose the camera (dist: to the bunny surface / the fox side / the grid; normal=0 drops the "
                           "bunny's normal map, ao=0 the fox's AO texture)",
                           [this, &app](const std::vector<std::string>& args) {
                               constexpr const char* USAGE = "ERR usage: testscene.show <materials|normalmap|skinned> "
                                                             "[dist=<m>] [normal=0|1] [ao=0|1]";
                               const std::optional<Scene> scene = args.empty() ? std::nullopt : ParseScene(args[0]);
                               std::map<std::string, std::string> options;
                               if (!scene || !Application::Debug::ParseKeyValues(
                                                 std::vector<std::string>(args.begin() + 1, args.end()),
                                                 { "dist", "normal", "ao" }, options)) {
                                   return std::string(USAGE);
                               }
                               float distance = 0.0f;
                               if (options.count("dist")) {
                                   const std::optional<float> d = Application::Debug::ParsePositiveFloat(options["dist"]);
                                   if (!d || *d < MIN_DISTANCE || *d > MAX_DISTANCE) {
                                       return std::string(USAGE);
                                   }
                                   distance = *d;
                               }
                               const std::optional<bool> normal = options.count("normal") ? ParseBit(options["normal"]) : true;
                               const std::optional<bool> ao = options.count("ao") ? ParseBit(options["ao"]) : true;
                               if (!normal || !ao) {
                                   return std::string(USAGE);
                               }
                               return Show(app, *scene, distance, *normal, *ao);
                           });
        registry->Register("testscene.status", "- current test scene, camera pose and which models loaded",
                           [this](const std::vector<std::string>&) { return StatusLine(); });
    }

    void TestSceneApp::OnUpdate(ApplicationCore& app, float)
    {
        ReleaseReplacedSceneObjects(app);
    }

    void TestSceneApp::OnRender(ApplicationCore& app)
    {
        ReleaseReplacedSceneObjects(app);
        if (!app.IsRendererReady()) {
            return;
        }
        app.RenderFrame();
    }

    void TestSceneApp::OnShutdown(ApplicationCore& app)
    {
        app.ClearObjects();
        m_camera = nullptr;
        m_gridSpheres.clear();
        m_bunny = nullptr;
        m_fox = nullptr;
    }
}

SASAMI_IMPLEMENT_APPLICATION(SasamiEngine::Sample::TestScene::TestSceneApp, 1280, 720, L"Test Scene App")
