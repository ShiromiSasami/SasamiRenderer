#include "UITab.h"

#include "UIRemote.h"
#include "imgui.h"

namespace SasamiEngine::inline Application::UI
{
    Tab::Tab(const char* label)
    {
        if (Remote::Info("tab", label ? label : "Tab")) {
            m_selected = true;
            m_captured = true;
            return;
        }
        m_selected = ImGui::BeginTabItem(label ? label : "Tab");
    }

    Tab::~Tab()
    {
        if (m_selected && !m_captured) {
            ImGui::EndTabItem();
        }
    }
}
