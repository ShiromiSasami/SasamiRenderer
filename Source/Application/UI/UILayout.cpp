#include "UILayout.h"

#include "UIRemote.h"
#include "imgui.h"

namespace SasamiEngine::inline Application::UI
{
    void Separator()
    {
        if (Remote::Info("separator", "")) return;
        ImGui::Separator();
    }
}
