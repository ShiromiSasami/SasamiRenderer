#pragma once

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
    namespace Debug { class DebugCommandRegistry; }

    // One feature's entry into the app tools. Today it carries only the feature's debug remote-control
    // commands; AppTools registers every built-in module in table order (Tools/AppTools.cpp), so adding
    // or dropping a feature is one row there.
    struct AppModule
    {
        const char* name;
        void (*registerCommands)(Debug::DebugCommandRegistry& registry, ApplicationCore& app);
    };
}

namespace SasamiEngine { using namespace Application; }
