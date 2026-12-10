#include "UITabBar.h"

#include "UIRemote.h"
#include "imgui.h"

namespace SasamiEngine::inline Application::UI
{
    TabBar::TabBar(const char* id)
    {
        if (Remote::IsCapturing()) {
            m_open = true;
            m_captured = true;
            return;
        }
        m_open = ImGui::BeginTabBar(id ? id : "TabBar");
    }

    TabBar::~TabBar()
    {
        if (m_open && !m_captured) {
            ImGui::EndTabBar();
        }
    }
}
