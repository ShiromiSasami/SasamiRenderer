#pragma once
#include "SwingPhysics.h"

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class SkinnedModel;
}

namespace SasamiEngine::Sample::Swing
{
    using Application::ApplicationCore;
    using Application::SkinnedModel;
    using Application::Gameplay::Vec3;

    class SwingPlayer;

    // The VRoid sample avatar (CC0 AvatarSample_D) placed on the player. It has no clips, so it stays in its
    // bind pose: the whole model turns to the heading, leans so its up axis points along the wire while
    // swinging (spring smoothed), and the CharacterAnimator look-at chain turns the head toward the anchor.
    // The model matrix is set here (EnableCharacterAnimator(false)); the animator keeps an identity frame, so the
    // look-at target is handed over in model space (leaned frame included).
    class SwingAvatar
    {
    public:
        bool Spawn(ApplicationCore& app);
        void Tick(ApplicationCore& app, const SwingPlayer& player, float dt);
        bool Loaded() const { return m_model != nullptr; }
        const Vec3& Up() const { return m_up; }

    private:
        SkinnedModel* m_model = nullptr;
        bool m_lookAt = false;
        Vec3 m_up{ 0.0f, 1.0f, 0.0f };
    };
}
