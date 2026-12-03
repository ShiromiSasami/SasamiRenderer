#include "Application/Editor/EditorStartupSettings.h"

#include <string_view>

#include "Application/Editor/EditorWindows.h"

#include "imgui.h"
#include "imgui_internal.h"

namespace SasamiEngine::Application::Editor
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

        void ReadLine(ImGuiContext*, ImGuiSettingsHandler*, void*, const char*)
        {
            // "Visible=" from older builds is read and dropped: the editor always starts shown
            // (Discord 2026-11-07). One `editor off` used to hide it in every app sharing imgui.ini.
        }

        void WriteAll(ImGuiContext*, ImGuiSettingsHandler*, ImGuiTextBuffer*)
        {
            // Nothing to keep; the next save removes the old entry.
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
