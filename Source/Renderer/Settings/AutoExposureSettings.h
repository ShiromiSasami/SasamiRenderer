#pragma once

namespace SasamiEngine::inline Renderer::Settings
{
    // Settings of the automatic exposure (RenderSettings::autoExposureSettings, AutoExposure).
    struct AutoExposureSettings
    {
        float key = 0.18f;           // middle grey the log-average luminance is mapped to (Reinhard 2002)
        float compensationEv = 0.0f; // exposure compensation in stops, added on top of key
        float minExposure = 0.05f;
        float maxExposure = 64.0f;
        float speed = 1.5f;          // adaptation rate per second (1 - exp(-dt * speed) per frame)
    };
}

namespace SasamiEngine { using namespace Renderer::Settings; }
namespace SasamiEngine::inline Renderer { using namespace Settings; }
