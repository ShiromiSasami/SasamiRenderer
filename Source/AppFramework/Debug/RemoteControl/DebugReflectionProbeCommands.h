#pragma once

namespace SasamiEngine::App
{
    class ApplicationCore;

    namespace Debug
    {
        class DebugCommandRegistry;

        // render.probe: RP-1 box reflection probe (capture / on / off / status / selftest).
        void RegisterReflectionProbeCommands(DebugCommandRegistry& registry, ApplicationCore& app);
    }
}
namespace SasamiEngine { using namespace App; }
