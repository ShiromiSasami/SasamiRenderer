#include "UIButton.h"

#include "UIRemote.h"
#include "imgui.h"

namespace SasamiEngine::inline Application::UI
{
    bool Button(const char* label)
    {
        bool clicked = false;
        if (Remote::Click("button", label ? label : "Button", false, clicked)) return clicked;
        return ImGui::Button(label ? label : "Button");
    }
}
