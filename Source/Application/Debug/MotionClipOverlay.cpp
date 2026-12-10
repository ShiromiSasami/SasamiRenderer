#include "Application/Debug/MotionClipOverlay.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/WindOverlayProjection.h"
#include "Application/Object/Camera.h"
#include "Application/Viewport/EngineViewport.h"
#include "Renderer/Animation/ClipSampler.h"
#include "Renderer/Animation/PoseModelSpace.h"
#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        constexpr ImU32 LEFT_COLOR = IM_COL32(80, 160, 255, 255);
        constexpr ImU32 RIGHT_COLOR = IM_COL32(255, 90, 70, 255);
        constexpr ImU32 CENTER_COLOR = IM_COL32(240, 240, 240, 255);
        constexpr float LINE_THICKNESS = 2.0f;
        constexpr float JOINT_RADIUS = 2.5f;

        ImU32 SideColor(const char* name)
        {
            if (std::strncmp(name, "Left", 4) == 0) {
                return LEFT_COLOR;
            }
            if (std::strncmp(name, "Right", 5) == 0) {
                return RIGHT_COLOR;
            }
            return CENTER_COLOR;
        }

        int FindBone(const Renderer::Skeleton& skeleton, const char* name)
        {
            for (uint32_t i = 0; i < skeleton.boneCount; ++i) {
                if (std::strcmp(skeleton.boneName[i], name) == 0) {
                    return static_cast<int>(i);
                }
            }
            return -1;
        }
    }

    bool MotionClipOverlay::Load(const std::string& path, const Renderer::Anim::BvhImportSettings& settings, std::string& error)
    {
        auto clip = std::make_unique<Renderer::Anim::BvhClip>();
        if (!Renderer::Anim::LoadBvhFile(path, settings, *clip, error)) {
            return false;
        }
        m_clip = std::move(clip);
        m_path = path;
        m_time = 0.0f;
        m_playing = true;
        const Renderer::Skeleton& skeleton = m_clip->skeleton;
        // Kimodo wraps the hips in a "Root" joint that never moves; skip its bone line.
        m_wrapperBone = (skeleton.boneCount > 1 && std::strcmp(skeleton.boneName[0], "Root") == 0) ? 0 : -1;
        m_leftHandBone = FindBone(skeleton, "LeftHand");
        EvaluatePose(0.0f);
        return true;
    }

    void MotionClipOverlay::Clear()
    {
        m_clip.reset();
        m_path.clear();
        m_local.clear();
        m_model.clear();
    }

    void MotionClipOverlay::SetTime(float seconds)
    {
        m_time = seconds;
        m_playing = false;
        if (m_clip) {
            EvaluatePose(m_time);
        }
    }

    void MotionClipOverlay::SetPlacement(const float at[3])
    {
        m_at[0] = at[0];
        m_at[1] = at[1];
        m_at[2] = at[2];
    }

    void MotionClipOverlay::EvaluatePose(float time)
    {
        const Renderer::Anim::BvhClip& clip = *m_clip;
        m_local = Renderer::Anim::MakeBindPose(clip.skeleton);
        Renderer::Anim::SampleClip(clip.animation, Renderer::Anim::WrapClipTime(time, clip.animation.durationSec, true), m_local);
        Renderer::Anim::LocalToModel(clip.skeleton, m_local, m_model);
    }

    void MotionClipOverlay::Draw(ApplicationCore& app)
    {
        if (!m_clip) {
            return;
        }
        if (m_playing) {
            m_time += ImGui::GetIO().DeltaTime * m_speed;
            if (m_clip->animation.durationSec > 0.0f) {
                m_time = std::fmod(m_time, m_clip->animation.durationSec);
                if (m_time < 0.0f) {
                    m_time += m_clip->animation.durationSec;
                }
            } else {
                m_time = 0.0f;   // single-frame clip (e.g. a rest pose)
            }
            EvaluatePose(m_time);
        }

        const EngineViewport view = app.GetActiveView();
        Camera* camera = view.camera;
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        if (camera == nullptr || viewSize.x <= 0.0f || viewSize.y <= 0.0f) {
            return;
        }
        const Renderer::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        const Renderer::Skeleton& skeleton = m_clip->skeleton;

        std::vector<ImVec2> screen(skeleton.boneCount);
        std::vector<bool> visible(skeleton.boneCount, false);
        for (uint32_t i = 0; i < skeleton.boneCount && i < m_model.size(); ++i) {
            const Renderer::Anim::Vec3 p = Renderer::Anim::Mat4Translation(m_model[i]);
            const float world[3] = { p.x + m_at[0], p.y + m_at[1], p.z + m_at[2] };
            visible[i] = ProjectToOverlay(proxy, viewPos, viewSize, world, screen[i]);
        }

        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        drawList->PushClipRect(viewPos, ImVec2(viewPos.x + viewSize.x, viewPos.y + viewSize.y), true);
        for (uint32_t i = 0; i < skeleton.boneCount; ++i) {
            const int parent = skeleton.parentIndex[i];
            if (parent < 0 || parent == m_wrapperBone || !visible[i] || !visible[static_cast<size_t>(parent)]) {
                continue;
            }
            drawList->AddLine(screen[static_cast<size_t>(parent)], screen[i], SideColor(skeleton.boneName[i]), LINE_THICKNESS);
        }
        for (uint32_t i = 0; i < skeleton.boneCount; ++i) {
            if (visible[i] && static_cast<int>(i) != m_wrapperBone) {
                drawList->AddCircleFilled(screen[i], JOINT_RADIUS, SideColor(skeleton.boneName[i]));
            }
        }
        drawList->PopClipRect();
    }

    std::string MotionClipOverlay::Status() const
    {
        std::ostringstream out;
        out << std::fixed << std::setprecision(3);
        if (!m_clip) {
            out << "loaded=0";
            return out.str();
        }
        const Renderer::Anim::BvhClip& clip = *m_clip;
        out << "loaded=1 path=" << m_path << " bones=" << clip.skeleton.boneCount << " frames=" << clip.frameCount
            << " fps=" << (clip.frameTime > 0.0f ? 1.0f / clip.frameTime : 0.0f) << " duration=" << clip.animation.durationSec
            << " time=" << m_time << " playing=" << (m_playing ? 1 : 0) << " speed=" << m_speed
            << " at=" << m_at[0] << "," << m_at[1] << "," << m_at[2];
        if (!m_model.empty()) {
            // Model-space extents of the current pose (metres) and where the left hand sits relative to the hips:
            // facing +z in the engine's left-handed frame, the character's left is -x.
            Renderer::Anim::Vec3 lo = Renderer::Anim::Mat4Translation(m_model[0]);
            Renderer::Anim::Vec3 hi = lo;
            for (const Renderer::Anim::Mat4& m : m_model) {
                const Renderer::Anim::Vec3 p = Renderer::Anim::Mat4Translation(m);
                lo = { (std::min)(lo.x, p.x), (std::min)(lo.y, p.y), (std::min)(lo.z, p.z) };
                hi = { (std::max)(hi.x, p.x), (std::max)(hi.y, p.y), (std::max)(hi.z, p.z) };
            }
            out << " poseMin=" << lo.x << "," << lo.y << "," << lo.z << " poseMax=" << hi.x << "," << hi.y << "," << hi.z;
            const int hips = m_wrapperBone == 0 ? 1 : 0;
            if (m_leftHandBone >= 0 && static_cast<size_t>(hips) < m_model.size()) {
                const Renderer::Anim::Vec3 h = Renderer::Anim::Mat4Translation(m_model[static_cast<size_t>(hips)]);
                const Renderer::Anim::Vec3 l = Renderer::Anim::Mat4Translation(m_model[static_cast<size_t>(m_leftHandBone)]);
                out << " hips=" << h.x << "," << h.y << "," << h.z << " leftHandFromHips=" << (l.x - h.x) << ","
                    << (l.y - h.y) << "," << (l.z - h.z);
            }
        }
        return out.str();
    }
}
