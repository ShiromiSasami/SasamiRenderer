#pragma once

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // splat: 3D Gaussian Splatting scenes (.ply) loaded on a worker thread and drawn by GaussianSplatRenderPass.
        void RegisterSplatCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}
namespace SasamiEngine { using namespace Application; }
