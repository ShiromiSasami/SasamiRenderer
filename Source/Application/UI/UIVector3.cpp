#include "UIVector3.h"

#include "UIEditBuffer.h"
#include "UICommitPolicy.h"

#include "UIRemote.h"
#include "imgui.h"

namespace SasamiEngine::inline Application::UI
{
    bool Vector3(const char* label, float* xyz, float speed)
    {
        // Remote UI (UIRemote.h): captured instead of drawn
        { bool edited = false; if (Remote::Floats("vector", label, xyz, 3, 0.0f, 0.0f, nullptr, edited)) return edited; }

        // Realtime: submit the widget and report every frame it changes. The EditBuffer is
        // deliberately not used -- the caller writes the value straight back, so the getter it
        // reads next frame already returns the new value and there is nothing to snap back from.
        // IsItemDeactivatedAfterEdit is still checked so a Ctrl+click typed entry is not missed.
        if (CurrentCommitPolicy() == CommitPolicy::Realtime) {
            const bool changed = ImGui::DragFloat3(label, xyz, speed);
            return changed || ImGui::IsItemDeactivatedAfterEdit();
        }

        const ImGuiID id = ImGui::GetID(label);
        GetEditBuffer().TryLoad(id, xyz, 3);
        ImGui::DragFloat3(label, xyz, speed);
        if (ImGui::IsItemActive()) {
            GetEditBuffer().Store(id, xyz, 3);
            return false;
        }
        if (ImGui::IsItemDeactivatedAfterEdit()) {
            GetEditBuffer().Clear();
            return true;
        }
        if (ImGui::IsItemDeactivated()) {
            GetEditBuffer().Clear();
        }
        return false;
    }
}
