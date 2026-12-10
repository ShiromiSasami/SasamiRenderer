#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // Registers the material-layer debug commands (clearcoat.*, sheen.*, aniso.*, iridescence.* apply / ball)
        // against `app`.
        // Handlers run on the main thread between frames.
        void RegisterClearCoatCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}
