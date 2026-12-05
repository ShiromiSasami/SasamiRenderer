#include "CinemaCameraPath.h"

#include "ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/WindOverlayProjection.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIParts.h"
#include "Application/UI/UIText.h"
#include "Application/Viewport/EngineViewport.h"
#include "Object/Camera.h"
#include "imgui.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <optional>
#include "Application/RenderTypes/Graphics.h"

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr const char* kPathUsage =
            "cinema.path status|list|on|off|add|clear|selftest | show 0|1 | remove [i] | goto i | save [file] | load [file]"
            " | select i|none | pick x y | gizmo translate|rotate | set i x y z [yaw pitch] | time i T|auto | ease i E";

        // Relative path files live next to the exe (the working directory depends on how the app was started).
        std::string ResolveNextToExe(const std::string& file)
        {
            const std::filesystem::path path(file);
            if (path.is_absolute())
            {
                return file;
            }
            wchar_t exe[MAX_PATH] = {};
            if (GetModuleFileNameW(nullptr, exe, MAX_PATH) == 0)
            {
                return file;
            }
            return (std::filesystem::path(exe).parent_path() / path).string();
        }
    }

    const char* CinemaCameraPath::Usage()
    {
        return kPathUsage;
    }

    CameraKey CinemaCameraPath::CurrentCameraKey(const ApplicationCore& app) const
    {
        // The camera on screen: in Edit mode that is the editor's Scene view camera, which is the one
        // being flown around to place keys.
        CameraKey key;
        const Camera* camera = app.GetViewCamera();
        if (!camera)
        {
            return key;
        }
        const auto& p = camera->Transform().position;
        key.position[0] = p.x;
        key.position[1] = p.y;
        key.position[2] = p.z;
        key.yaw = camera->Yaw();
        key.pitch = camera->Pitch();
        return key;
    }

    void CinemaCameraPath::Follow(ApplicationCore& app, Camera* camera, float loopTime, float loopSeconds) const
    {
        // Edit mode belongs to the editor camera (keys are placed from it), so the path only drives Game/Play.
        if (!m_on || !camera || m_path.Keys().size() < 2 || app.GetEditorMode() == EditorMode::Edit)
        {
            return;
        }
        const float loop = (std::max)(loopSeconds, 1e-3f);
        CameraKey key;
        if (m_path.Evaluate(loopTime / loop, key))
        {
            camera->SetTarget(key.position[0], key.position[1], key.position[2]);
            camera->SetYawPitch(key.yaw, key.pitch);
        }
    }

    void CinemaCameraPath::DrawOverlay(ApplicationCore& app, float loopTime, float loopSeconds)
    {
        const bool edit = app.GetEditorMode() == EditorMode::Edit;
        const Application::EngineViewport view = app.GetActiveView();
        Camera* camera = view.camera;
        const ImVec2 viewPos(view.x, view.y);
        const ImVec2 viewSize(view.width, view.height);
        if ((!edit && !m_show) || m_path.Keys().empty() || !camera || viewSize.x <= 0.0f || viewSize.y <= 0.0f)
        {
            m_keyEditor.Draw(app, m_path);
            return;
        }
        const Application::Graphics::RenderCameraProxy proxy = camera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
        ImDrawList* drawList = ImGui::GetBackgroundDrawList();
        constexpr ImU32 kLine = IM_COL32(255, 200, 60, 220);
        constexpr ImU32 kKey = IM_COL32(255, 120, 40, 255);
        constexpr ImU32 kHead = IM_COL32(80, 220, 255, 255);
        const size_t keys = m_path.Keys().size();
        if (keys >= 2)
        {
            // Polyline in parameter space (16 points per segment): a segment behind the camera just breaks the line.
            constexpr int kSteps = 16;
            ImVec2 previous;
            bool previousVisible = false;
            for (size_t segment = 0; segment < keys; ++segment)
            {
                for (int k = 0; k <= kSteps; ++k)
                {
                    if (segment > 0 && k == 0)
                    {
                        continue;
                    }
                    const CameraKey p = m_path.EvaluateSegment(segment, float(k) / float(kSteps));
                    ImVec2 screen;
                    const bool visible = Debug::ProjectToOverlay(proxy, viewPos, viewSize, p.position, screen);
                    if (visible && previousVisible)
                    {
                        drawList->AddLine(previous, screen, kLine, 2.0f);
                    }
                    previous = screen;
                    previousVisible = visible;
                }
            }
        }
        for (size_t i = 0; i < keys; ++i)
        {
            const CameraKey& key = m_path.Keys()[i];
            ImVec2 screen;
            if (!Debug::ProjectToOverlay(proxy, viewPos, viewSize, key.position, screen))
            {
                continue;
            }
            drawList->AddCircleFilled(screen, 5.0f, kKey);
            if (int(i) == m_keyEditor.Selected())
            {
                drawList->AddCircle(screen, 10.0f, IM_COL32(255, 255, 255, 255), 16, 2.0f);
            }
            // Viewing direction: 1 m along the key's yaw/pitch (Camera convention: yaw 0 = +z, + pitch looks down).
            const float cp = std::cos(key.pitch);
            const float tip[3] = { key.position[0] + std::sin(key.yaw) * cp, key.position[1] - std::sin(key.pitch),
                                   key.position[2] + std::cos(key.yaw) * cp };
            ImVec2 tipScreen;
            if (Debug::ProjectToOverlay(proxy, viewPos, viewSize, tip, tipScreen))
            {
                drawList->AddLine(screen, tipScreen, kKey, 2.0f);
            }
            char label[8];
            std::snprintf(label, sizeof(label), "%zu", i);
            drawList->AddText(ImVec2(screen.x + 7.0f, screen.y - 7.0f), kKey, label);
        }
        // Where the camera would be now on the path.
        CameraKey now;
        const float loop = (std::max)(loopSeconds, 1e-3f);
        ImVec2 nowScreen;
        if (keys >= 2 && m_path.Evaluate(loopTime / loop, now) &&
            Debug::ProjectToOverlay(proxy, viewPos, viewSize, now.position, nowScreen))
        {
            drawList->AddCircle(nowScreen, 7.0f, kHead, 16, 2.0f);
        }
        m_keyEditor.Draw(app, m_path);
    }

    std::string CinemaCameraPath::Command(ApplicationCore& app, Camera* camera, const std::vector<std::string>& args,
                                          float loopSeconds)
    {
        const std::string verb = args.empty() ? "status" : args[0];
        char buffer[256];
        if (verb == "on" || verb == "off")
        {
            m_on = verb == "on";
        }
        else if (verb == "show" && args.size() > 1 && (args[1] == "0" || args[1] == "1"))
        {
            m_show = args[1] == "1";
        }
        else if (verb == "add")
        {
            m_path.Add(CurrentCameraKey(app));
        }
        else if (verb == "remove")
        {
            size_t index = m_path.Keys().empty() ? 0 : m_path.Keys().size() - 1;
            if (args.size() > 1)
            {
                const std::optional<int> i = Debug::ParseInt(args[1]);
                if (!i || *i < 0)
                {
                    return "ERR bad index";
                }
                index = size_t(*i);
            }
            if (!m_path.Remove(index))
            {
                return "ERR no such key";
            }
        }
        else if (verb == "clear")
        {
            m_path.Clear();
        }
        else if (verb == "goto")
        {
            const std::optional<int> i = args.size() > 1 ? Debug::ParseInt(args[1]) : std::nullopt;
            if (!i || *i < 0 || size_t(*i) >= m_path.Keys().size() || !camera)
            {
                return "ERR usage: cinema.path goto <index>";
            }
            const CameraKey& key = m_path.Keys()[size_t(*i)];
            camera->SetTarget(key.position[0], key.position[1], key.position[2]);
            camera->SetYawPitch(key.yaw, key.pitch);
        }
        else if (verb == "save" || verb == "load")
        {
            if (args.size() > 1)
            {
                m_file = args[1];
            }
            const std::string file = ResolveNextToExe(m_file);
            const bool ok = verb == "save" ? m_path.Save(file) : m_path.Load(file);
            if (!ok)
            {
                return "ERR cannot " + verb + " " + file;
            }
        }
        else if (verb == "select" && args.size() > 1)
        {
            if (args[1] == "none")
            {
                m_keyEditor.Select(-1);
            }
            else
            {
                const std::optional<int> i = Debug::ParseInt(args[1]);
                if (!i || *i < 0 || size_t(*i) >= m_path.Keys().size())
                {
                    return "ERR no such key";
                }
                m_keyEditor.Select(*i);
            }
        }
        else if (verb == "pick" && args.size() > 2)
        {
            // Same hit test as a click (viewport pixels), without the click itself.
            const std::optional<float> x = Debug::ParseFloat(args[1]);
            const std::optional<float> y = Debug::ParseFloat(args[2]);
            const Application::EngineViewport view = app.GetActiveView();
            Camera* viewCamera = view.camera;
            const ImVec2 viewSize(view.width, view.height);
            if (!x || !y || !viewCamera)
            {
                return "ERR usage: cinema.path pick x y";
            }
            const Application::Graphics::RenderCameraProxy proxy = viewCamera->BuildRenderCameraProxy(viewSize.x, viewSize.y);
            m_keyEditor.Select(PickCameraKey(proxy, viewSize.x, viewSize.y, m_path, *x, *y, 10.0f));
        }
        else if (verb == "gizmo" && args.size() > 1 && (args[1] == "translate" || args[1] == "rotate"))
        {
            m_keyEditor.SetOperation(args[1] == "rotate" ? CameraPathKeyEditor::Operation::Rotate
                                                         : CameraPathKeyEditor::Operation::Translate);
        }
        else if (verb == "set" && (args.size() == 5 || args.size() == 7))
        {
            const std::optional<int> i = Debug::ParseInt(args[1]);
            if (!i || *i < 0 || size_t(*i) >= m_path.Keys().size())
            {
                return "ERR no such key";
            }
            CameraKey key = m_path.Keys()[size_t(*i)];
            float values[5] = { key.position[0], key.position[1], key.position[2], key.yaw, key.pitch };
            for (size_t a = 2; a < args.size(); ++a)
            {
                const std::optional<float> v = Debug::ParseFloat(args[a]);
                if (!v)
                {
                    return "ERR bad number " + args[a];
                }
                values[a - 2] = *v;
            }
            key.position[0] = values[0];
            key.position[1] = values[1];
            key.position[2] = values[2];
            key.yaw = values[3];
            key.pitch = values[4];
            m_path.SetKey(size_t(*i), key);
        }
        else if ((verb == "time" || verb == "ease") && args.size() == 3)
        {
            // Stage E2-2c: when the camera passes key i (lap fraction, "auto" = by arc length) / its slow-down.
            const std::optional<int> i = Debug::ParseInt(args[1]);
            if (!i || *i < 0 || size_t(*i) >= m_path.Keys().size())
            {
                return "ERR no such key";
            }
            CameraKey key = m_path.Keys()[size_t(*i)];
            const std::optional<float> v = args[2] == "auto" ? std::optional<float>(-1.0f) : Debug::ParseFloat(args[2]);
            if (!v || (verb == "ease" && (*v < 0.0f || *v > 1.0f)) || (verb == "time" && *v >= 1.0f))
            {
                return verb == "ease" ? "ERR ease is 0..1" : "ERR time is 0..1 (exclusive) or auto";
            }
            (verb == "time" ? key.time : key.ease) = *v;
            m_path.SetKey(size_t(*i), key);
        }
        else if (verb == "selftest")
        {
            std::string failed;
            const int passed = CameraSpline::SelfTest(failed);
            std::snprintf(buffer, sizeof(buffer), "%s checks=%d failed=%s", failed.empty() ? "OK" : "ERR", passed,
                          failed.empty() ? "none" : failed.c_str());
            return buffer;
        }
        else if (verb == "list")
        {
            std::string out = "OK";
            if (m_path.IgnoredTimes() > 0)
            {
                out += " ignoredTimes=" + std::to_string(m_path.IgnoredTimes());
            }
            const auto& keys = m_path.Keys();
            for (size_t i = 0; i < keys.size(); ++i)
            {
                std::snprintf(buffer, sizeof(buffer), " [%zu]%.2f,%.2f,%.2f/%.3f,%.3f t=%.3f%s e=%.2f", i, keys[i].position[0],
                              keys[i].position[1], keys[i].position[2], keys[i].yaw, keys[i].pitch, m_path.KeyTime(i),
                              keys[i].time < 0.0f && i > 0 ? "(auto)" : "", keys[i].ease);
                out += buffer;
            }
            return out;
        }
        else if (verb != "status")
        {
            return std::string("ERR usage: ") + kPathUsage;
        }
        m_keyEditor.Validate(m_path);
        std::snprintf(buffer, sizeof(buffer),
                      "OK on=%d show=%d keys=%zu length=%.2f m loop=%.1f s speed=%.2f m/s file=%s selected=%d gizmo=%s edits=%u",
                      m_on ? 1 : 0, m_show ? 1 : 0, m_path.Keys().size(), m_path.Length(), loopSeconds,
                      m_path.Length() / (std::max)(loopSeconds, 1e-3f), m_file.c_str(),
                      m_keyEditor.Selected(), CameraPathKeyOperationName(m_keyEditor.GetOperation()), m_keyEditor.EditCount());
        return buffer;
    }

    void CinemaCameraPath::DrawUi(ApplicationCore& app, float loopSeconds)
    {
        if (!UI::CollapsingHeader("Camera path"))
        {
            return;
        }
        UI::Checkbox("Follow path (Game / Play)", &m_on);
        ImGui::SameLine();
        UI::Checkbox("Show outside Edit", &m_show);
        UI::Text("keys %zu  length %.1f m  %.2f m/s", m_path.Keys().size(), m_path.Length(),
                 m_path.Length() / (std::max)(loopSeconds, 1e-3f));
        if (UI::Button("Add key from camera"))
        {
            m_path.Add(CurrentCameraKey(app));
        }
        ImGui::SameLine();
        if (UI::Button("Remove last") && !m_path.Keys().empty())
        {
            m_path.Remove(m_path.Keys().size() - 1);
        }
        ImGui::SameLine();
        if (UI::Button("Clear"))
        {
            m_path.Clear();
        }
        if (UI::Button("Save"))
        {
            m_path.Save(ResolveNextToExe(m_file));
        }
        ImGui::SameLine();
        if (UI::Button("Load"))
        {
            m_path.Load(ResolveNextToExe(m_file));
        }
        ImGui::SameLine();
        ImGui::TextUnformatted(m_file.c_str());
        // Stage E2-2b: the key picked in the viewport (Edit mode); numbers here for precise values.
        m_keyEditor.Validate(m_path);
        const int selected = m_keyEditor.Selected();
        int op = m_keyEditor.GetOperation() == CameraPathKeyEditor::Operation::Rotate ? 1 : 0;
        UI::RadioButton("Move key", &op, 0);
        ImGui::SameLine();
        UI::RadioButton("Turn key", &op, 1);
        m_keyEditor.SetOperation(op == 1 ? CameraPathKeyEditor::Operation::Rotate : CameraPathKeyEditor::Operation::Translate);
        if (selected < 0)
        {
            ImGui::TextUnformatted("Click a key in the viewport (Edit mode) to edit it.");
            return;
        }
        CameraKey key = m_path.Keys()[size_t(selected)];
        UI::Text("Key %d", selected);
        bool edited = UI::DragFloat3("Position", key.position, 0.05f);
        edited |= UI::SliderAngle("Yaw", &key.yaw, -360.0f, 360.0f);
        edited |= UI::SliderAngle("Pitch", &key.pitch, -89.0f, 89.0f);
        // Stage E2-2c: timing. Key 0 is always passed at the start of the lap.
        if (selected > 0)
        {
            bool autoTime = key.time < 0.0f;
            if (UI::Checkbox("Auto time", &autoTime))
            {
                key.time = autoTime ? -1.0f : m_path.KeyTime(size_t(selected));
                edited = true;
            }
            if (!autoTime)
            {
                edited |= UI::SliderFloat("Time (lap)", &key.time, 0.001f, 0.999f, "%.3f");
            }
            else
            {
                UI::Text("Time (lap) %.3f (by length)", m_path.KeyTime(size_t(selected)));
            }
        }
        edited |= UI::SliderFloat("Ease", &key.ease, 0.0f, 1.0f, "%.2f");
        if (m_path.IgnoredTimes() > 0)
        {
            UI::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "%u key time(s) not increasing, ignored", m_path.IgnoredTimes());
        }
        if (edited)
        {
            m_path.SetKey(size_t(selected), key);
        }
        if (UI::Button("Key from camera"))
        {
            CameraKey fromCamera = CurrentCameraKey(app);
            fromCamera.time = key.time;
            fromCamera.ease = key.ease;
            m_path.SetKey(size_t(selected), fromCamera);
        }
        ImGui::SameLine();
        if (UI::Button("Deselect"))
        {
            m_keyEditor.Select(-1);
        }
    }
}
