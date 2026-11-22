#include "AppFramework/Editor/EditorStartupSettings.h"

#include <string_view>

#include "AppFramework/Editor/EditorWindows.h"

#include "imgui.h"
#include "imgui_internal.h"

namespace SasamiEngine::App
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
            constexpr std::string_view KEY = "Visible=";
            const std::string_view text(line);
            if (text.substr(0, KEY.size()) == KEY && text.size() > KEY.size())
            {
                static_cast<EditorWindows*>(entry)->SetVisible(text[KEY.size()] != '0');
            }
        }

        void WriteAll(ImGuiContext*, ImGuiSettingsHandler* handler, ImGuiTextBuffer* buf)
        {
            const auto* editor = static_cast<const EditorWindows*>(handler->UserData);
            buf->appendf("[%s][State]\n", TYPE_NAME);
            buf->appendf("Visible=%d\n\n", editor->IsVisible() ? 1 : 0);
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
