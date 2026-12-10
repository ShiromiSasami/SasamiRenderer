#include "UIText.h"

#include "UIRemote.h"
#include "imgui.h"

#include <cstdarg>
#include <cstdio>

namespace SasamiEngine::inline Application::UI
{
    void Text(const char* fmt, ...)
    {
        va_list args;
        va_start(args, fmt);
        if (Remote::IsCapturing()) {
            char buf[1024];
            std::vsnprintf(buf, sizeof(buf), fmt, args);
            Remote::Info("text", buf);
            va_end(args);
            return;
        }
        ImGui::TextV(fmt, args);
        va_end(args);
    }

    void TextDisabled(const char* fmt, ...)
    {
        va_list args;
        va_start(args, fmt);
        if (Remote::IsCapturing()) {
            char buf[1024];
            std::vsnprintf(buf, sizeof(buf), fmt, args);
            Remote::Info("disabled", buf);
            va_end(args);
            return;
        }
        ImGui::TextDisabledV(fmt, args);
        va_end(args);
    }
}
