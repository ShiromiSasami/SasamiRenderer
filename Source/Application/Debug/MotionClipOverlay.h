#pragma once

#include "Renderer/Animation/AnimPose.h"
#include "Renderer/Animation/BvhLoader.h"

#include <memory>
#include <string>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Debug
{
    // Plays one imported clip (BVH, e.g. a Kimodo text-to-motion result) on its own skeleton and draws
    // it as a stick figure over the frame (ImGui background lines, no depth test). There is no mesh:
    // retargeting onto a skinned character is a later stage. Time advances by ImGui's frame dt in Draw,
    // so it stops while the UI is hidden.
    class MotionClipOverlay
    {
    public:
        bool Load(const std::string& path, const Renderer::Anim::BvhImportSettings& settings, std::string& error);
        void Clear();

        bool IsLoaded() const { return m_clip != nullptr; }
        void SetPlaying(bool playing) { m_playing = playing; }
        void SetTime(float seconds);
        void SetSpeed(float speed) { m_speed = speed; }
        void SetPlacement(const float at[3]);

        void Draw(ApplicationCore& app);
        std::string Status() const;

    private:
        void EvaluatePose(float time);

        std::unique_ptr<Renderer::Anim::BvhClip> m_clip;
        std::string m_path;
        Renderer::Anim::LocalPose m_local;
        Renderer::Anim::ModelPose m_model;
        float m_time = 0.0f;
        float m_speed = 1.0f;
        bool m_playing = true;
        float m_at[3] = {};
        int m_wrapperBone = -1;    // Kimodo's "Root" wrapper at the origin; its line to the hips is not drawn
        int m_leftHandBone = -1;
    };
}
