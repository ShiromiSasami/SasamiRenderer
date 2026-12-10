#include "UIParts.h"

#include "UIRemote.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application::UI
{
    namespace
    {
        // Floats part: captured, or drawn by `draw`.
        template <typename DrawFn>
        bool FloatsPart(const char* kind, const char* label, float* v, int n, float vMin, float vMax,
                        const char* format, DrawFn draw)
        {
            bool edited = false;
            if (Remote::Floats(kind, label, v, n, vMin, vMax, format, edited)) return edited;
            return draw();
        }

        std::string Format(const char* fmt, va_list args)
        {
            char buf[1024];
            std::vsnprintf(buf, sizeof(buf), fmt, args);
            return buf;
        }
    }

    bool Checkbox(const char* label, bool* v)
    {
        bool edited = false;
        if (Remote::Bool("check", label, v, edited)) return edited;
        return ImGui::Checkbox(label, v);
    }

    bool SliderFloat(const char* label, float* v, float vMin, float vMax, const char* format, ImGuiSliderFlags flags)
    {
        return FloatsPart("slider", label, v, 1, vMin, vMax, format,
                          [&] { return ImGui::SliderFloat(label, v, vMin, vMax, format, flags); });
    }

    bool SliderFloat2(const char* label, float v[2], float vMin, float vMax, const char* format, ImGuiSliderFlags flags)
    {
        return FloatsPart("slider", label, v, 2, vMin, vMax, format,
                          [&] { return ImGui::SliderFloat2(label, v, vMin, vMax, format, flags); });
    }

    bool SliderFloat3(const char* label, float v[3], float vMin, float vMax, const char* format, ImGuiSliderFlags flags)
    {
        return FloatsPart("slider", label, v, 3, vMin, vMax, format,
                          [&] { return ImGui::SliderFloat3(label, v, vMin, vMax, format, flags); });
    }

    bool SliderInt(const char* label, int* v, int vMin, int vMax, const char* format, ImGuiSliderFlags flags)
    {
        bool edited = false;
        if (Remote::Int("int", label, v, vMin, vMax, edited)) return edited;
        return ImGui::SliderInt(label, v, vMin, vMax, format, flags);
    }

    bool SliderAngle(const char* label, float* vRad, float vDegreesMin, float vDegreesMax, const char* format,
                     ImGuiSliderFlags flags)
    {
        constexpr float DEG = 3.14159265358979f / 180.0f;
        return FloatsPart("angle", label, vRad, 1, vDegreesMin * DEG, vDegreesMax * DEG, format,
                          [&] { return ImGui::SliderAngle(label, vRad, vDegreesMin, vDegreesMax, format, flags); });
    }

    bool DragFloat(const char* label, float* v, float vSpeed, float vMin, float vMax, const char* format,
                   ImGuiSliderFlags flags)
    {
        return FloatsPart("drag", label, v, 1, vMin, vMax, format,
                          [&] { return ImGui::DragFloat(label, v, vSpeed, vMin, vMax, format, flags); });
    }

    bool DragFloat2(const char* label, float v[2], float vSpeed, float vMin, float vMax, const char* format,
                    ImGuiSliderFlags flags)
    {
        return FloatsPart("drag", label, v, 2, vMin, vMax, format,
                          [&] { return ImGui::DragFloat2(label, v, vSpeed, vMin, vMax, format, flags); });
    }

    bool DragFloat3(const char* label, float v[3], float vSpeed, float vMin, float vMax, const char* format,
                    ImGuiSliderFlags flags)
    {
        return FloatsPart("drag", label, v, 3, vMin, vMax, format,
                          [&] { return ImGui::DragFloat3(label, v, vSpeed, vMin, vMax, format, flags); });
    }

    bool DragInt(const char* label, int* v, float vSpeed, int vMin, int vMax, const char* format, ImGuiSliderFlags flags)
    {
        bool edited = false;
        if (Remote::Int("intdrag", label, v, vMin, vMax, edited)) return edited;
        return ImGui::DragInt(label, v, vSpeed, vMin, vMax, format, flags);
    }

    bool InputInt(const char* label, int* v, int step, int stepFast, ImGuiInputTextFlags flags)
    {
        bool edited = false;
        if (Remote::Int("intdrag", label, v, 0, 0, edited)) return edited;
        return ImGui::InputInt(label, v, step, stepFast, flags);
    }

    bool InputFloat(const char* label, float* v, float step, float stepFast, const char* format, ImGuiInputTextFlags flags)
    {
        return FloatsPart("drag", label, v, 1, 0.0f, 0.0f, format,
                          [&] { return ImGui::InputFloat(label, v, step, stepFast, format, flags); });
    }

    bool ColorEdit3(const char* label, float col[3], ImGuiColorEditFlags flags)
    {
        return FloatsPart("color", label, col, 3, 0.0f, 0.0f, nullptr,
                          [&] { return ImGui::ColorEdit3(label, col, flags); });
    }

    bool ColorEdit4(const char* label, float col[4], ImGuiColorEditFlags flags)
    {
        return FloatsPart("color", label, col, 4, 0.0f, 0.0f, nullptr,
                          [&] { return ImGui::ColorEdit4(label, col, flags); });
    }

    bool Combo(const char* label, int* currentItem, const char* const items[], int itemsCount, int popupMaxHeightInItems)
    {
        if (Remote::IsCapturing()) {
            std::vector<std::string> options;
            for (int i = 0; i < itemsCount; ++i) options.emplace_back(items[i] ? items[i] : "");
            bool edited = false;
            Remote::Choice(label, currentItem, options, edited);
            return edited;
        }
        return ImGui::Combo(label, currentItem, items, itemsCount, popupMaxHeightInItems);
    }

    bool Combo(const char* label, int* currentItem, const char* itemsSeparatedByZeros, int popupMaxHeightInItems)
    {
        if (Remote::IsCapturing()) {
            std::vector<std::string> options;
            for (const char* p = itemsSeparatedByZeros; p && *p; p += std::strlen(p) + 1) options.emplace_back(p);
            bool edited = false;
            Remote::Choice(label, currentItem, options, edited);
            return edited;
        }
        return ImGui::Combo(label, currentItem, itemsSeparatedByZeros, popupMaxHeightInItems);
    }

    bool RadioButton(const char* label, bool active)
    {
        bool clicked = false;
        if (Remote::Click("radio", label, active, clicked)) return clicked;
        return ImGui::RadioButton(label, active);
    }

    bool RadioButton(const char* label, int* v, int vButton)
    {
        const bool pressed = RadioButton(label, *v == vButton);
        if (pressed) *v = vButton;
        return pressed;
    }

    bool Selectable(const char* label, bool selected, ImGuiSelectableFlags flags, const ImVec2& size)
    {
        bool clicked = false;
        if (Remote::Click("selectable", label, selected, clicked)) return clicked;
        return ImGui::Selectable(label, selected, flags, size);
    }

    bool Button(const char* label, const ImVec2& size)
    {
        bool clicked = false;
        if (Remote::Click("button", label, false, clicked)) return clicked;
        return ImGui::Button(label, size);
    }

    bool SmallButton(const char* label)
    {
        bool clicked = false;
        if (Remote::Click("button", label, false, clicked)) return clicked;
        return ImGui::SmallButton(label);
    }

    bool CollapsingHeader(const char* label, ImGuiTreeNodeFlags flags)
    {
        if (Remote::Info("section", label)) return true;
        return ImGui::CollapsingHeader(label, flags);
    }

    bool TreeNode(const char* label)
    {
        if (Remote::Info("section", label)) return true;
        return ImGui::TreeNode(label);
    }

    void TreePop()
    {
        if (Remote::IsCapturing()) return;   // TreeNode pushed nothing while capturing
        ImGui::TreePop();
    }

    void TextColored(const ImVec4& col, const char* fmt, ...)
    {
        va_list args;
        va_start(args, fmt);
        if (Remote::IsCapturing()) {
            Remote::Info("text", Format(fmt, args));
        } else {
            ImGui::TextColoredV(col, fmt, args);
        }
        va_end(args);
    }

    void TextWrapped(const char* fmt, ...)
    {
        va_list args;
        va_start(args, fmt);
        if (Remote::IsCapturing()) {
            Remote::Info("text", Format(fmt, args));
        } else {
            ImGui::TextWrappedV(fmt, args);
        }
        va_end(args);
    }

    void BulletText(const char* fmt, ...)
    {
        va_list args;
        va_start(args, fmt);
        if (Remote::IsCapturing()) {
            Remote::Info("text", "- " + Format(fmt, args));
        } else {
            ImGui::BulletTextV(fmt, args);
        }
        va_end(args);
    }

    void SeparatorText(const char* label)
    {
        if (Remote::Info("section", label)) return;
        ImGui::SeparatorText(label);
    }
}
