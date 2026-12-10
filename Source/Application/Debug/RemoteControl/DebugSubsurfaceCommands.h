#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // Registers the screen-space subsurface scattering debug commands (render.sss, sss.apply, sss.candle,
        // sss.avatar) against `app`. Handlers run on the main thread between frames.
        void RegisterSubsurfaceCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}
