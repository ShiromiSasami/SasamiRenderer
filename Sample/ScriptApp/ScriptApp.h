#pragma once

#include "IApplication.h"
#include "Object/Camera.h"
#include "DotNetHost.h"
#include <string>
#include <vector>
#include <boost/signals2/connection.hpp>

namespace SasamiEngine::Sample::Script
{
    // C# scripting sample: starts .NET through hostfxr, calls a C# method and lets C# call the C++ log.
    // `script.selftest` checks both directions from the CLI.
    class ScriptApp : public IApplication
    {
    public:
        void OnInit(ApplicationCore& app) override;
        void OnUpdate(ApplicationCore& app, float deltaTime) override;
        void OnRender(ApplicationCore& app) override;
        void OnShutdown(ApplicationCore& app) override;

    private:
        bool StartScripting(std::string& error);
        std::string RunSelfTest() const;

        using InitializeFn = int (*)(void* logFunction);
        using AddFn = int (*)(int a, int b);
        using PingFn = void (*)(int value);

        DotNetHost m_dotnet;
        AddFn m_add = nullptr;
        PingFn m_ping = nullptr;
        std::string m_scriptError;

        std::vector<boost::signals2::scoped_connection> m_inputConnections;
        Camera* m_camera = nullptr;
    };
}
