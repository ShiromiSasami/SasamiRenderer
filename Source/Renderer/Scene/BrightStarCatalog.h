#pragma once

#include "Renderer/Graphics/BrightStarCatalog.h"

namespace SasamiEngine::Renderer
{
    using Renderer::Graphics::BrightStarCatalogStats;
    using Renderer::Graphics::BuildBrightStarGrid;
    using Renderer::Graphics::RunBrightStarCatalogSelfTest;
    using Renderer::Graphics::kStarGridWidth;
    using Renderer::Graphics::kStarGridHeight;
    using Renderer::Graphics::kStarGridMaxPerCell;
    using Renderer::Graphics::kStarBrightnessScale;
}

namespace SasamiEngine { using namespace Renderer; }
