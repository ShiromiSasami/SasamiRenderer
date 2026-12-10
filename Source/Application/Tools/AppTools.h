#pragma once

#include <memory>

#include "Application/IAppTools.h"
#include "Application/Editor/EditorModeController.h"

namespace SasamiEngine::inline Application
{
    namespace Debug { class DebugRemoteControlServer; class DebugCommandRegistry; class DebugOverlays; }
    namespace Editor { class EditorWindows; class DirectionalLightGizmo; }
}

namespace SasamiEngine::inline Application::Tools
{
    // Owns the editor windows, the sun gizmo, the debug overlays and the debug remote control, and
    // runs them for ApplicationCore through IAppTools. Main thread only.
    class AppTools final : public Runtime::IAppTools
    {
    public:
        // Starts the remote control when SASAMI_DEBUG_REMOTE=1; its handlers capture `app`.
        explicit AppTools(ApplicationCore& app);
        ~AppTools() override;
        AppTools(const AppTools&) = delete;
        AppTools& operator=(const AppTools&) = delete;

        void RegisterImGui(ApplicationCore& app) override;
        void UpdateEditorMode(ApplicationCore& app) override;
        void AfterGameUpdate(ApplicationCore& app, float deltaTime) override;
        bool PresentsEditorView() const override;
        void StopRemoteControl() override;
        void Shutdown(ApplicationCore& app) override;

        // Voxel / wind / stream / particle-character / smoke overlays and the frame recorder
        // (Application/Debug/DebugOverlays.h).
        Debug::DebugOverlays& GetDebugOverlays() { return *m_debugOverlays; }
        // Sun marker overlay, toggled from the directional light's Details.
        Editor::DirectionalLightGizmo& GetDirectionalLightGizmo() { return *m_directionalLightGizmo; }
        Editor::EditorWindows& GetEditorWindows() { return *m_editorWindows; }
        // Debug remote-control command registry, or null when SASAMI_DEBUG_REMOTE was not
        // set at startup. Exposed so an application can register commands for state that
        // lives in the application rather than here -- the PBR sample's gizmo toggles are
        // sample state, and pushing them into the framework just to make them scriptable
        // would put sample concerns in the framework.
        //
        // Register only from the main thread. DebugCommandRegistry has no internal
        // synchronization; it is safe because the transport thread only enqueues request
        // lines and DebugRemoteControlServer::DrainPendingCommands is what reads the map,
        // on the main thread. Registering from any other thread races with that drain.
        Debug::DebugCommandRegistry* GetDebugCommandRegistry();

    private:
        void StartRemoteControl(ApplicationCore& app);

        // Declaration order is the old ApplicationCore member order, so they are destroyed the same way.
        std::unique_ptr<Debug::DebugOverlays> m_debugOverlays;
        std::unique_ptr<Editor::DirectionalLightGizmo> m_directionalLightGizmo;
        std::unique_ptr<Editor::EditorWindows> m_editorWindows;
        bool m_editorStartupApplied = false; // the editor starts shown once; imgui.ini may override it
        Editor::EditorModeController m_editorModeController;
        // Null unless SASAMI_DEBUG_REMOTE=1 was set at startup.
        std::unique_ptr<Debug::DebugRemoteControlServer> m_debugRemoteControl;
    };

    // The tools RunApplication installed on `app`; throws std::logic_error when there are none.
    AppTools& Get(ApplicationCore& app);
    inline Debug::DebugOverlays& GetDebugOverlays(ApplicationCore& app) { return Get(app).GetDebugOverlays(); }
    inline Editor::DirectionalLightGizmo& GetDirectionalLightGizmo(ApplicationCore& app) { return Get(app).GetDirectionalLightGizmo(); }
    inline Editor::EditorWindows& GetEditorWindows(ApplicationCore& app) { return Get(app).GetEditorWindows(); }
    // Null when no tools are installed or SASAMI_DEBUG_REMOTE was not set.
    Debug::DebugCommandRegistry* GetDebugCommandRegistry(ApplicationCore& app);
}
