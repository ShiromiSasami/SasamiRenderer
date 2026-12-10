#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // Registers gameplay.ragdoll (Gameplay::Ragdoll on a skinned model's skeleton, stepped from the
        // command, not drawn). Handlers run on the main thread between frames.
        void RegisterRagdollCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}
