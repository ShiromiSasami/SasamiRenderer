#pragma once

#include <wtypes.h>

#include "Application/EditorMode.h"

namespace SasamiEngine::Application::Runtime
{
    class ApplicationCore;

    class IApplication
    {
    public:
        virtual ~IApplication() = default;
        virtual void OnInit(ApplicationCore& app) { (void)app; }
        virtual void OnUpdate(ApplicationCore& app, float deltaTime) { (void)app; (void)deltaTime; }
        virtual void OnRender(ApplicationCore& app) { (void)app; }
        virtual void OnShutdown(ApplicationCore& app) { (void)app; }
        virtual void OnResize(ApplicationCore& app, UINT width, UINT height) { (void)app; (void)width; (void)height; }
        // Editor mode change (EditorModeController, before this frame's OnUpdate). The camera pose has already
        // been switched; an app that wants Edit to hold its game time and Play to start from its beginning
        // does that here and checks ApplicationCore::GetEditorMode() in OnUpdate. Default: nothing changes.
        virtual void OnEditorModeChanged(ApplicationCore& app, EditorMode from, EditorMode to)
        {
            (void)app; (void)from; (void)to;
        }
    };
}
namespace SasamiEngine::Application { using namespace Runtime; }
namespace SasamiEngine { using namespace Application; }
