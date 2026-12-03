#pragma once

#include "Common/Graphics/BrightStarCatalog.h"

namespace SasamiEngine::Renderer
{
    using Common::Graphics::BrightStarCatalogStats;
    using Common::Graphics::BuildBrightStarGrid;
    using Common::Graphics::RunBrightStarCatalogSelfTest;
    using Common::Graphics::kStarGridWidth;
    using Common::Graphics::kStarGridHeight;
    using Common::Graphics::kStarGridMaxPerCell;
    using Common::Graphics::kStarBrightnessScale;
}

namespace SasamiEngine { using namespace Renderer; }
