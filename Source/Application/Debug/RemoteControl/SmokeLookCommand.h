#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Debug
{
    // `smoke.look [status] [opacity= density= speed= radius= dissipation= buoyancy= size= cells=] | reset`:
    // the pipe twin of the Smoke tab's "Size / density" section (SmokeLookControls).
    void RegisterSmokeLookCommand(Application::ApplicationCore& app);
}
