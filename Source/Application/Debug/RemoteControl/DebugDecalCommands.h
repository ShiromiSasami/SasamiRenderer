#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // render.decal: decal method (off / deferred), placing, listing and clearing decals.
        void RegisterDecalCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}
