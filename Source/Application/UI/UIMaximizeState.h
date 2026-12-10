#pragma once

#include <string>

namespace SasamiEngine::inline Application::UI
{
    // What fills the editor's work area in place of the docked layout (Discord 2026-11-07: "each
    // window can go full screen in the viewport"). Empty = the normal layout; VIEW = the 3D view;
    // any other value = the panel window of that name. The dock layout itself is never changed:
    // while something is maximized the dock space is only kept alive (ImGuiDockNodeFlags_KeepAliveOnly),
    // so restoring brings every panel back where it was.
    // A request takes effect at the next Apply() (ImGuiCoordinator::NewFrame, before the dock space),
    // so the dock space, the panels and the view see the same state for a whole frame.
    class MaximizeState
    {
    public:
        static constexpr const char* VIEW = "##View";

        void Request(const std::string& target) { m_pending = target; }
        // Maximizes `target`, or restores when it is already the pending target.
        void Toggle(const std::string& target) { m_pending = (m_pending == target) ? std::string() : target; }
        void Restore() { m_pending.clear(); }
        void Apply() { m_current = m_pending; }

        const std::string& Current() const { return m_current; }
        const std::string& Pending() const { return m_pending; }
        bool IsActive() const { return !m_current.empty(); }
        bool IsView() const { return m_current == VIEW; }
        bool IsPanel(const std::string& name) const { return IsActive() && !IsView() && m_current == name; }

    private:
        std::string m_current;
        std::string m_pending;
    };

    // CPU checks of the request / toggle / apply bookkeeping (no ImGui calls). Returns failures, adds to `checks`.
    int RunMaximizeStateSelfTest(int& checks);
}
