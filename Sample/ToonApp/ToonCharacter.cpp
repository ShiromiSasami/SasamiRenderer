#include "ToonCharacter.h"

#include "ApplicationCore.h"
#include "Object/SkinnedModel.h"
#include "Application/RenderTypes/Materials.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
import Sasami.Common;

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace SasamiEngine::Sample::Toon
{
    namespace
    {
        constexpr const char* AVATAR_PATH = "Models/VRoidAvatarSampleD/AvatarSample_D.glb";
        // VRoid AvatarSample_D hair primitives (the range `toon.hair mesh=18..64` was tuned on).
        constexpr size_t HAIR_FIRST_MESH = 18;
        constexpr size_t HAIR_LAST_MESH = 64;
        // Head sphere centre in the bind pose, model space (eye height of AvatarSample_D, the
        // ToonHeadNormalSettings default). It rides with the head bone from there.
        constexpr Anim::Vec3 HEAD_CENTER_REST{ 0.0f, 1.45f, 0.0f };
        // VRoid faces -Z with identity bind rotations, so these are the head bone's local axes too.
        constexpr Anim::Vec3 HEAD_FORWARD_REST{ 0.0f, 0.0f, -1.0f };
        constexpr Anim::Vec3 HEAD_RIGHT_REST{ 1.0f, 0.0f, 0.0f };
        constexpr Anim::Vec3 HEAD_UP_REST{ 0.0f, 1.0f, 0.0f };

        void Store(const Anim::Vec3& v, float out[3])
        {
            out[0] = v.x;
            out[1] = v.y;
            out[2] = v.z;
        }
    }

    bool ToonCharacter::Spawn(ApplicationCore& app, float x, float y, float z)
    {
        m_model = app.CreateSkinnedModel();
        if (!m_model) {
            DebugLog("ToonCharacter: model creation failed.\n");
            return false;
        }
        SkinnedMeshComponent& mesh = m_model->SkinnedMeshComponentRef();
        // Synchronous: SkinnedMeshComponent has no async path.
        if (!mesh.LoadModel(AVATAR_PATH)) {
            DebugLog("ToonCharacter: avatar load failed.\n");
            app.DeleteObject(m_model);
            m_model = nullptr;
            return false;
        }
        // The VRoid T-pose faces -Z, i.e. towards the sample camera, so no rotation is needed.
        mesh.SetTranslation(x, y, z);
        ApplyToonMaterials();

        m_headJoint = -1;
        Anim::CharacterAnimatorSettings guessed;
        if (mesh.EnableCharacterAnimator(true) &&
            Anim::CharacterAnimator::AutoConfigureHumanoid(*mesh.GetSkeleton(), guessed) &&
            !guessed.lookAt.joints.empty())
        {
            // No clips: the state machine holds the bind pose and only the look-at chain moves it.
            Anim::CharacterAnimatorSettings& settings = mesh.GetCharacterAnimator()->Settings();
            settings.lookAt = guessed.lookAt;
            settings.lookAt.forward = HEAD_FORWARD_REST;
            settings.lookAtEnabled = true;
            m_headJoint = guessed.lookAt.joints.front();
        }
        char line[160];
        std::snprintf(line, sizeof(line), "ToonCharacter: skinned avatar loaded, head joint %d (%s).\n", m_headJoint,
                      m_headJoint >= 0 ? mesh.GetSkeleton()->boneName[m_headJoint] : "none, head frame stays fixed");
        DebugLog(line);
        return true;
    }

    void ToonCharacter::Tick(ApplicationCore& app, float deltaTime)
    {
        if (!m_model) {
            return;
        }
        // scene.load / ClearObjects delete the model behind our back.
        const std::vector<SkinnedModel*> models = app.GetSkinnedModels();
        if (std::find(models.begin(), models.end(), m_model) == models.end()) {
            m_model = nullptr;
            return;
        }
        SkinnedMeshComponent& mesh = m_model->SkinnedMeshComponentRef();
        Anim::CharacterAnimator* animator = mesh.GetCharacterAnimator();
        if (!animator || m_headJoint < 0 || static_cast<size_t>(m_headJoint) >= animator->Model().size()) {
            return;
        }
        if (m_sway) {
            m_time += deltaTime;
        }

        const Anim::Mat4 modelToWorld = animator->ModelToWorld();
        const Anim::Mat4 bindHead =
            Anim::Mat4InverseAffine(Anim::Mat4FromColumnMajor(mesh.GetSkeleton()->inverseBindPose[m_headJoint]));
        // 1 m in front of the face: a slow side-to-side look with a small nod.
        const Anim::Vec3 headBind = Anim::Mat4Translation(bindHead);
        const Anim::Vec3 targetModel{ headBind.x + 0.5f * std::sin(0.7f * m_time),
                                      headBind.y + 0.15f * std::sin(1.1f * m_time),
                                      headBind.z - 1.0f };
        animator->SetLookAtTarget(Anim::Mat4TransformPoint(modelToWorld, targetModel));

        // How far the head moved from its bind pose, in world space. The pose is the one
        // UpdateAnimation built last frame (SyncSkinnedModelsToRenderer runs after OnUpdate), so the
        // frame trails the drawn head by one frame.
        const Anim::Mat4 headDelta = Anim::Mat4Mul(
            modelToWorld, Anim::Mat4Mul(animator->Model()[m_headJoint], Anim::Mat4InverseAffine(bindHead)));
        Store(Anim::Mat4TransformPoint(headDelta, HEAD_CENTER_REST), m_center);
        Store(Anim::Normalize(Anim::Mat4TransformVector(headDelta, HEAD_FORWARD_REST), HEAD_FORWARD_REST), m_forward);
        Store(Anim::Normalize(Anim::Mat4TransformVector(headDelta, HEAD_RIGHT_REST), HEAD_RIGHT_REST), m_right);
        Store(Anim::Normalize(Anim::Mat4TransformVector(headDelta, HEAD_UP_REST), HEAD_UP_REST), m_up);
        app.SetToonHeadFrame(m_center, m_forward, m_right, m_up);
    }

    std::string ToonCharacter::Command(const std::vector<std::string>& args)
    {
        constexpr const char* USAGE = "ERR usage: toon.character [sway=0|1] [time=<s>]";
        if (!m_model) {
            return "ERR the character is not loaded";
        }
        // Parse everything first so an ERR leaves the state untouched.
        bool sway = m_sway;
        float timeValue = m_time;
        for (const std::string& arg : args) {
            const size_t eq = arg.find('=');
            if (eq == std::string::npos) {
                return USAGE;
            }
            const std::string key = arg.substr(0, eq);
            const std::string value = arg.substr(eq + 1);
            if (key == "sway" && (value == "0" || value == "1")) {
                sway = value == "1";
            }
            else if (key == "time") {
                const std::optional<float> time = Application::Debug::ParseFiniteFloat(value);
                if (!time) {
                    return USAGE;
                }
                timeValue = *time;
            }
            else {
                return USAGE;
            }
        }
        m_sway = sway;
        m_time = timeValue;
        // The frame below is the one pushed last; a new time shows up after two frames.
        char line[320];
        std::snprintf(line, sizeof(line),
                      "OK sway=%d time=%.3f head=%d center=%.4f,%.4f,%.4f forward=%.4f,%.4f,%.4f "
                      "right=%.4f,%.4f,%.4f up=%.4f,%.4f,%.4f",
                      m_sway ? 1 : 0, m_time, m_headJoint, m_center[0], m_center[1], m_center[2],
                      m_forward[0], m_forward[1], m_forward[2], m_right[0], m_right[1], m_right[2],
                      m_up[0], m_up[1], m_up[2]);
        return line;
    }

    void ToonCharacter::ApplyToonMaterials()
    {
        SkinnedMeshComponent& mesh = m_model->SkinnedMeshComponentRef();
        for (size_t meshIndex = 0; meshIndex < mesh.GetMeshCount(); ++meshIndex) {
            SurfaceMaterial material = *mesh.GetMaterial(meshIndex);
            material.shadingModel = ShadingModel::Toon;
            // VRoid writes MToon's emissive into glTF emissiveFactor (the hair glows otherwise).
            material.emissive[0] = 0.0f;
            material.emissive[1] = 0.0f;
            material.emissive[2] = 0.0f;
            material.toonHair = meshIndex >= HAIR_FIRST_MESH && meshIndex <= HAIR_LAST_MESH;
            mesh.SetMaterial(meshIndex, material);
        }
        char line[96];
        std::snprintf(line, sizeof(line), "ToonCharacter: toon materials applied to %zu meshes.\n", mesh.GetMeshCount());
        DebugLog(line);
    }
}
