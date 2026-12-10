#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    class SkinnedModel;
}

namespace SasamiEngine::Sample::Toon
{
    using Application::ApplicationCore;
    using Application::SkinnedModel;

    // The anime test character of the sample (CC0 VRoid AvatarSample_D), loaded as a skinned model.
    // Every material is switched to toon shading (what `toon.apply all` does for static models),
    // emission is cleared and the hair meshes get the angel ring. The file has no clips, so the
    // bind pose is moved by the CharacterAnimator look-at chain (head, neck, spine) aiming at a
    // point that sways in front of the face. Each frame the head bone's world transform is handed
    // to ApplicationCore::SetToonHeadFrame so the face shadow, hair strands and head sphere follow it.
    class ToonCharacter
    {
    public:
        bool Spawn(ApplicationCore& app, float x, float y, float z);
        // Moves the look-at target and pushes the head frame. Call every frame.
        void Tick(ApplicationCore& app, float deltaTime);
        // `toon.character [sway=0|1] [time=<s>]`: status line with the head frame pushed last.
        std::string Command(const std::vector<std::string>& args);

    private:
        void ApplyToonMaterials();

        SkinnedModel* m_model = nullptr;
        int m_headJoint = -1;
        bool m_sway = true;
        float m_time = 0.0f;
        float m_center[3] = {};
        float m_forward[3] = {};
        float m_right[3] = {};
        float m_up[3] = {};
    };
}
