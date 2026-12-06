#include "SwingAvatar.h"
#include "SwingPlayer.h"

#include "ApplicationCore.h"
#include "Object/SkinnedModel.h"
import Sasami.Common;

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace SasamiEngine::Sample::Swing
{
    using namespace Anim;

    namespace
    {
        constexpr const char* AVATAR_PATH = "Models/VRoidAvatarSampleD/AvatarSample_D.glb";
        constexpr float PIVOT_HEIGHT = 0.8f;       // the lean turns about the body centre, this far above the feet
        constexpr float LEAN_HALFLIFE = 0.12f;
        constexpr float MAX_LEAN_COS = 0.2f;       // up never tilts further than ~78 degrees from vertical
        constexpr float HEAD_HEIGHT = 1.45f;
    }

    bool SwingAvatar::Spawn(ApplicationCore& app)
    {
        m_model = app.CreateSkinnedModel();
        if (!m_model) {
            DebugLog("SwingAvatar: model creation failed.\n");
            return false;
        }
        SkinnedMeshComponent& mesh = m_model->SkinnedMeshComponentRef();
        if (!mesh.LoadModel(AVATAR_PATH)) {
            DebugLog("SwingAvatar: avatar load failed; the player is drawn as an overlay marker.\n");
            app.DeleteObject(m_model);
            m_model = nullptr;
            return false;
        }
        m_lookAt = false;
        CharacterAnimatorSettings guessed;
        if (mesh.EnableCharacterAnimator(false) &&
            CharacterAnimator::AutoConfigureHumanoid(*mesh.GetSkeleton(), guessed) &&
            !guessed.lookAt.joints.empty())
        {
            CharacterAnimator* animator = mesh.GetCharacterAnimator();
            CharacterAnimatorSettings& settings = animator->Settings();
            settings.lookAt = guessed.lookAt;
            settings.lookAt.forward = Vec3{ 0.0f, 0.0f, -1.0f };   // VRoid faces -Z
            settings.lookAtEnabled = true;
            settings.applyRootMotion = false;
            // Identity frame: the look-at target is given in model space (see Tick).
            animator->SetWorldTransform(Vec3{}, 0.0f, 1.0f);
            m_lookAt = true;
        }
        char line[128];
        std::snprintf(line, sizeof(line), "SwingAvatar: avatar loaded, look-at %s.\n", m_lookAt ? "on" : "unavailable");
        DebugLog(line);
        return true;
    }

    void SwingAvatar::Tick(ApplicationCore& app, const SwingPlayer& player, float dt)
    {
        // Up: along the wire while swinging, vertical otherwise; smoothed so attach / release do not snap.
        Vec3 goal{ 0.0f, 1.0f, 0.0f };
        if (player.Wire().attached) {
            goal = Normalize(player.Wire().anchor - player.Center(), goal);
            if (goal.y < MAX_LEAN_COS) {
                const Vec3 flat = Normalize(Vec3{ goal.x, 0.0f, goal.z }, Vec3{ 0.0f, 0.0f, 1.0f });
                const float side = std::sqrt(1.0f - MAX_LEAN_COS * MAX_LEAN_COS);
                goal = flat * side + Vec3{ 0.0f, MAX_LEAN_COS, 0.0f };
            }
        }
        const float blend = 1.0f - std::exp2(-dt / LEAN_HALFLIFE);
        m_up = Normalize(Lerp(m_up, goal, blend), goal);

        if (!m_model) {
            return;
        }
        const std::vector<SkinnedModel*> models = app.GetSkinnedModels();
        if (std::find(models.begin(), models.end(), m_model) == models.end()) {
            m_model = nullptr;   // scene.load removed it
            return;
        }

        // Model axes: X right, Y up, Z back (VRoid looks down -Z). Row-major, row vectors.
        const float yaw = player.Yaw();
        const Vec3 facing{ std::sin(yaw), 0.0f, std::cos(yaw) };
        const Vec3 up = m_up;
        Vec3 back = Normalize((facing * -1.0f) - up * Dot(facing * -1.0f, up), Vec3{ 0.0f, 0.0f, 1.0f });
        const Vec3 right = Normalize(Cross(up, back), Vec3{ 1.0f, 0.0f, 0.0f });
        back = Cross(right, up);
        const Vec3 pivot = player.Feet() + Vec3{ 0.0f, PIVOT_HEIGHT, 0.0f };
        const Vec3 origin = pivot - up * PIVOT_HEIGHT;
        const float matrix[16] = {
            right.x, right.y, right.z, 0.0f,
            up.x, up.y, up.z, 0.0f,
            back.x, back.y, back.z, 0.0f,
            origin.x, origin.y, origin.z, 1.0f,
        };
        SkinnedMeshComponent& mesh = m_model->SkinnedMeshComponentRef();
        mesh.SetModelMatrix(matrix);

        if (m_lookAt) {
            if (CharacterAnimator* animator = mesh.GetCharacterAnimator()) {
                std::optional<Vec3> target;
                if (player.Wire().attached) {
                    const Vec3 d = player.Wire().anchor - origin;
                    target = Vec3{ Dot(d, right), Dot(d, up), Dot(d, back) };
                }
                else {
                    target = Vec3{ 0.0f, HEAD_HEIGHT, -2.0f };   // straight ahead
                }
                animator->SetLookAtTarget(target);
            }
        }
    }
}
