#pragma once

#include "imgui.h"

namespace SasamiEngine::Application::UI
{
    // ImGui-compatible parts: the same names, arguments and return values as the ImGui widgets they
    // wrap, so moving a call site is a rename (ImGui::SliderFloat -> UI::SliderFloat). What the rename
    // buys is the remote UI (UIRemote.h): while it captures, these parts write themselves to the JSON
    // instead of drawing, and an edit sent from the browser comes back as their return value.
    // They report every change like ImGui does (no EditBuffer); for "only on release" use UI::Volume.
    bool Checkbox(const char* label, bool* v);
    bool SliderFloat(const char* label, float* v, float vMin, float vMax, const char* format = "%.3f",
                     ImGuiSliderFlags flags = 0);
    bool SliderFloat2(const char* label, float v[2], float vMin, float vMax, const char* format = "%.3f",
                      ImGuiSliderFlags flags = 0);
    bool SliderFloat3(const char* label, float v[3], float vMin, float vMax, const char* format = "%.3f",
                      ImGuiSliderFlags flags = 0);
    bool SliderInt(const char* label, int* v, int vMin, int vMax, const char* format = "%d",
                   ImGuiSliderFlags flags = 0);
    bool SliderAngle(const char* label, float* vRad, float vDegreesMin = -360.0f, float vDegreesMax = 360.0f,
                     const char* format = "%.0f deg", ImGuiSliderFlags flags = 0);
    bool DragFloat(const char* label, float* v, float vSpeed = 1.0f, float vMin = 0.0f, float vMax = 0.0f,
                   const char* format = "%.3f", ImGuiSliderFlags flags = 0);
    bool DragFloat2(const char* label, float v[2], float vSpeed = 1.0f, float vMin = 0.0f, float vMax = 0.0f,
                    const char* format = "%.3f", ImGuiSliderFlags flags = 0);
    bool DragFloat3(const char* label, float v[3], float vSpeed = 1.0f, float vMin = 0.0f, float vMax = 0.0f,
                    const char* format = "%.3f", ImGuiSliderFlags flags = 0);
    bool DragInt(const char* label, int* v, float vSpeed = 1.0f, int vMin = 0, int vMax = 0,
                 const char* format = "%d", ImGuiSliderFlags flags = 0);
    bool InputInt(const char* label, int* v, int step = 1, int stepFast = 100, ImGuiInputTextFlags flags = 0);
    bool InputFloat(const char* label, float* v, float step = 0.0f, float stepFast = 0.0f,
                    const char* format = "%.3f", ImGuiInputTextFlags flags = 0);
    bool ColorEdit3(const char* label, float col[3], ImGuiColorEditFlags flags = 0);
    bool ColorEdit4(const char* label, float col[4], ImGuiColorEditFlags flags = 0);
    bool Combo(const char* label, int* currentItem, const char* const items[], int itemsCount,
               int popupMaxHeightInItems = -1);
    bool Combo(const char* label, int* currentItem, const char* itemsSeparatedByZeros,
               int popupMaxHeightInItems = -1);
    bool RadioButton(const char* label, bool active);
    bool RadioButton(const char* label, int* v, int vButton);
    bool Selectable(const char* label, bool selected = false, ImGuiSelectableFlags flags = 0,
                    const ImVec2& size = ImVec2(0, 0));
    bool Button(const char* label, const ImVec2& size);
    bool SmallButton(const char* label);
    // Captured as a "section" heading; always open while capturing so its content is captured too.
    bool CollapsingHeader(const char* label, ImGuiTreeNodeFlags flags = 0);
    bool TreeNode(const char* label);
    void TreePop();

    void TextColored(const ImVec4& col, const char* fmt, ...) IM_FMTARGS(2);
    void TextWrapped(const char* fmt, ...) IM_FMTARGS(1);
    void BulletText(const char* fmt, ...) IM_FMTARGS(1);
    void SeparatorText(const char* label);
}
namespace SasamiEngine { using namespace Application; }
