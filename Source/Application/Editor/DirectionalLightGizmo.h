#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Editor
{
    // Screen-space sun marker + direction arrow for the directional light (ImGui background draw list,
    // view camera). Moved out of PBRApp (was RenderingApp's overlay) so the Details panel of the
    // directional light can toggle it in every app. Hidden by default; PBRApp turns it on from its
    // settings file. Drawn as an ImGuiCoordinator overlay registered by ApplicationCore.
    class DirectionalLightGizmo
    {
    public:
        bool IsVisible() const { return m_visible; }
        void SetVisible(bool visible) { m_visible = visible; }
        void Draw(ApplicationCore& app) const;

    private:
        bool m_visible = false;
    };
}

namespace SasamiEngine::inline Application { using namespace Editor; }
