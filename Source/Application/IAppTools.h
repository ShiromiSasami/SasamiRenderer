#pragma once

namespace SasamiEngine::inline Application::Runtime
{
    class ApplicationCore;

    // The editor and debug tools as ApplicationCore drives them, so the framework does not name the
    // Application/Editor and Application/Debug types (they depend on the framework, not the other way).
    // The implementation is Tools::AppTools, installed by RunApplication (ApplicationEntryPoint.h).
    // Without one the app runs as a plain game: the mode stays Game, no editor, overlays or debug pipe.
    class IAppTools
    {
    public:
        virtual ~IAppTools() = default;

        // After every ImGui init (ImGuiCoordinator::Shutdown drops every overlay): registers the draws.
        virtual void RegisterImGui(ApplicationCore& app) = 0;
        // Before the game's OnUpdate: derives game / edit / play and reports a change through
        // ApplicationCore::NotifyEditorModeChanged.
        virtual void UpdateEditorMode(ApplicationCore& app) = 0;
        // After the game's OnUpdate: runs the queued debug commands, then the overlays' per-frame work.
        virtual void AfterGameUpdate(ApplicationCore& app, float deltaTime) = 0;
        // Whether the editor shows the scene in its view area (editor shown, not playing full window).
        virtual bool PresentsEditorView() const = 0;
        // First step of ~ApplicationCore: the command handlers capture the app.
        virtual void StopRemoteControl() = 0;
        // After the game's OnShutdown and the asset loader's shutdown: stops the overlays' workers.
        virtual void Shutdown(ApplicationCore& app) = 0;
    };
}
