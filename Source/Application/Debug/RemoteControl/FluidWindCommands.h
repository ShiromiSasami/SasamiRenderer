#pragma once

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}

namespace SasamiEngine::inline Application::Debug
{
    // `fluid.wind add|list|remove|clear|sample|selftest` on the Renderer's DynamicWindSources.
    void RegisterFluidWindCommands(Application::ApplicationCore& app);

    // FG-1: turns the water fog sheet on or off. Turning it on also enables the VolumetricFog pass when it
    // is off (with its own height fog density set to 0, so only the sheet shows); returns that note or "".
    const char* SetWaterFogEnabled(Application::ApplicationCore& app, bool enabled);
}
