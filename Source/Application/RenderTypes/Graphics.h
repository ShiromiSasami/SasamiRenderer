#pragma once

// Renderer graphics types re-exported for Sample code, which may not name Renderer directly
// (check-layer-dependencies.ps1, SASAMI001).
#include "Renderer/Graphics/BrightStarCatalog.h"
#include "Renderer/Graphics/FluidSettings.h"
#include "Renderer/Graphics/GIBakeStatus.h"
#include "Renderer/Graphics/GeneratedIblData.h"
#include "Renderer/Graphics/GpuPassTiming.h"
#include "Renderer/Graphics/RenderCameraProxy.h"
#include "Renderer/Graphics/SsaoStabilitySettings.h"
#include "Renderer/Graphics/WaterAndAtmosphereSettings.h"

namespace SasamiEngine::Application::Graphics
{
    using Renderer::Graphics::AerialPerspectiveSettings;
    using Renderer::Graphics::BrightStarCatalogStats;
    using Renderer::Graphics::BuildBrightStarGrid;
    using Renderer::Graphics::FluidCurrentSettings;
    using Renderer::Graphics::FluidWindWaveSettings;
    using Renderer::Graphics::FoamThicknessSettings;
    using Renderer::Graphics::GI_BVH_MISSING_BVH_NODES;
    using Renderer::Graphics::GI_BVH_MISSING_INSTANCES;
    using Renderer::Graphics::GI_BVH_MISSING_MATERIALS;
    using Renderer::Graphics::GI_BVH_MISSING_MESH_INFO;
    using Renderer::Graphics::GI_BVH_MISSING_SWRT_NOT_INITIALIZED;
    using Renderer::Graphics::GI_BVH_MISSING_TLAS_NODES;
    using Renderer::Graphics::GI_BVH_MISSING_TRIANGLES;
    using Renderer::Graphics::GIBakeState;
    using Renderer::Graphics::GIBakeStatus;
    using Renderer::Graphics::GeneratedIblData;
    using Renderer::Graphics::GpuPassTiming;
    using Renderer::Graphics::OceanRippleParams;
    using Renderer::Graphics::OceanSurfaceShading;
    using Renderer::Graphics::RenderCameraProxy;
    using Renderer::Graphics::RunBrightStarCatalogSelfTest;
    using Renderer::Graphics::SmokeBuoyancyMode;
    using Renderer::Graphics::SsaoBlurMode;
    using Renderer::Graphics::SsaoNoiseMode;
    using Renderer::Graphics::SsaoStabilitySettings;
    using Renderer::Graphics::UnderwaterSettings;
    using Renderer::Graphics::WaterFogSettings;
}
