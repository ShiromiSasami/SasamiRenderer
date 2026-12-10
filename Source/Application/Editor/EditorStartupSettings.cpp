#include "Application/Editor/EditorStartupSettings.h"

#include <cstdio>
#include <string_view>

#include "Application/Editor/EditorWindows.h"

#include "imgui.h"
#include "imgui_internal.h"

namespace SasamiEngine::inline Application::Editor
{
    namespace
    {
        constexpr const char* TYPE_NAME = "SasamiEditor";

        void* ReadOpen(ImGuiContext*, ImGuiSettingsHandler* handler, const char* name)
        {
            // One entry only; any name maps to the editor.
            (void)name;
            return handler->UserData;
        }

        void ReadLine(ImGuiContext*, ImGuiSettingsHandler*, void* entry, const char* line)
        {
            // "Visible=" from older builds is read and dropped: the editor always starts shown
            // (Discord 2026-11-07). One `editor off` used to hide it in every app sharing imgui.ini.
            // "ShowStats=" is the FPS overlay's View > Show FPS state (ED-2), kept across runs.
            int value = 0;
            if (sscanf_s(line, "ShowStats=%d", &value) == 1)
            {
                static_cast<EditorWindows*>(entry)->StatsOverlay().SetVisible(value != 0);
            }
        }

        void WriteAll(ImGuiContext*, ImGuiSettingsHandler* handler, ImGuiTextBuffer* buffer)
        {
            EditorWindows& editor = *static_cast<EditorWindows*>(handler->UserData);
            buffer->appendf("[%s][State]\nShowStats=%d\n\n", TYPE_NAME, editor.StatsOverlay().IsVisible() ? 1 : 0);
        }
    }

    void EditorStartupSettings::Register(EditorWindows& editor)
    {
        if (ImGui::GetCurrentContext() == nullptr || ImGui::FindSettingsHandler(TYPE_NAME) != nullptr)
        {
            return;
        }
        ImGuiSettingsHandler handler;
        handler.TypeName = TYPE_NAME;
        handler.TypeHash = ImHashStr(TYPE_NAME);
        handler.ReadOpenFn = ReadOpen;
        handler.ReadLineFn = ReadLine;
        handler.WriteAllFn = WriteAll;
        handler.UserData = &editor;
        ImGui::AddSettingsHandler(&handler);
    }

    void EditorStartupSettings::MarkDirty()
    {
        if (ImGui::GetCurrentContext() != nullptr)
        {
            ImGui::MarkIniSettingsDirty();
        }
    }
}
