#include "UIMaximizedWindow.h"

#include <string>

#include "UIMaximizeState.h"
#include "imgui.h"

namespace SasamiEngine::inline Application::UI
{
    bool BeginMaximizedWindow(const char* title, MaximizeState& state)
    {
        const ImGuiViewport* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(viewport->WorkPos, ImGuiCond_Always);
        ImGui::SetNextWindowSize(viewport->WorkSize, ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(1.0f);   // the 3D view behind it keeps rendering; do not show it through
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize
                                     | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
        const std::string label = std::string(title) + " (maximized)###SasamiMaximizedPanel";
        if (!ImGui::Begin(label.c_str(), nullptr, flags))
        {
            return false;
        }
        if (ImGui::Button("Restore"))
        {
            state.Restore();
        }
        ImGui::SetItemTooltip("Back to the docked layout (Esc, or Shift+Space)");
        ImGui::Separator();
        return true;
    }
}
