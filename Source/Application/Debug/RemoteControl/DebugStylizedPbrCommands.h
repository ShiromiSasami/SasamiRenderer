#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // Registers the stylized PBR debug commands (stylized, stylized.apply, stylized.grade) against `app`.
        // Handlers run on the main thread between frames.
        void RegisterStylizedPbrCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}
