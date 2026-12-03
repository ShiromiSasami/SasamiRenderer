#pragma once

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // Registers the lightmap debug commands (lightmap selftest | scene | status | png).
        // Handlers run on the main thread between frames; the scene build runs on its own thread.
        void RegisterLightmapCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}

namespace SasamiEngine { using namespace Application; }
