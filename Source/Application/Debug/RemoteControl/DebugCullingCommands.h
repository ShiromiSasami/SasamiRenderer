#pragma once

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // Registers the culling debug commands (hzb) against `app`.
        // Handlers run on the main thread between frames.
        void RegisterCullingCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}

namespace SasamiEngine { using namespace Application; }
