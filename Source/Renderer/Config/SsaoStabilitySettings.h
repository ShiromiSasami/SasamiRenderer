#pragma once

#include "Common/Graphics/SsaoStabilitySettings.h"

namespace SasamiEngine::Renderer::Config
{
    using Common::Graphics::SsaoStabilitySettings;
    using Common::Graphics::SsaoNoiseMode;
    using Common::Graphics::SsaoBlurMode;
}

namespace SasamiEngine::Renderer { using namespace Config; }
namespace SasamiEngine { using namespace Renderer; }
