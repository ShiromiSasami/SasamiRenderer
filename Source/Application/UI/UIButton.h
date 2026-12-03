#pragma once

namespace SasamiEngine::Application::UI
{
    // Button part. Returns true on the frame the button is clicked,
    // matching ImGui::Button.
    bool Button(const char* label);
}
namespace SasamiEngine { using namespace Application; }
