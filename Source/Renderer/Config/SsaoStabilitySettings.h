#pragma once

#include "Renderer/Graphics/SsaoStabilitySettings.h"

namespace SasamiEngine::Renderer::Config
{
    using Renderer::Graphics::SsaoStabilitySettings;
    using Renderer::Graphics::SsaoNoiseMode;
    using Renderer::Graphics::SsaoBlurMode;
}

namespace SasamiEngine::Renderer { using namespace Config; }
namespace SasamiEngine { using namespace Renderer; }
