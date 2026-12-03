#pragma once

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // Registers mesh.slice / mesh.fracture (run-time plane cuts of static models, StaticModelSlicer).
        // Handlers run on the main thread between frames.
        void RegisterMeshSliceCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}

namespace SasamiEngine { using namespace Application; }
