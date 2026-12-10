#pragma once

// Renderer material types re-exported for Sample code (see Graphics.h).
#include "Renderer/Materials/SurfaceMaterial.h"
#include "Renderer/Materials/SurfaceMaterialFactory.h"

namespace SasamiEngine::inline Application::Materials
{
    using Renderer::Materials::MakeOpaqueSurfaceMaterial;
    using Renderer::Materials::MaterialWorkflow;
    using Renderer::Materials::ShadingModel;
    using Renderer::Materials::SurfaceMaterial;
}
