#pragma once

// Renderer graphics types re-exported for Sample code, which may not name Renderer directly
// (check-layer-dependencies.ps1, SASAMI001).
#include "Renderer/Graphics/BrightStarCatalog.h"
#include "Renderer/Settings/FluidSettings.h"
#include "Renderer/Graphics/GIBakeStatus.h"
#include "Renderer/Graphics/GeneratedIblData.h"
#include "Renderer/Graphics/GpuPassTiming.h"
#include "Renderer/Graphics/RenderCameraProxy.h"
#include "Renderer/Settings/SsaoStabilitySettings.h"
#include "Renderer/Settings/WaterAndAtmosphereSettings.h"

namespace SasamiEngine::inline Application::Graphics
{
    using Renderer::Settings::AerialPerspectiveSettings;
    using Renderer::Graphics::BrightStarCatalogStats;
    using Renderer::Graphics::BuildBrightStarGrid;
    using Renderer::Settings::FluidCurrentSettings;
    using Renderer::Settings::FluidWindWaveSettings;
    using Renderer::Settings::FoamThicknessSettings;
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
    using Renderer::Settings::OceanRippleParams;
    using Renderer::Settings::OceanSurfaceShading;
    using Renderer::Graphics::RenderCameraProxy;
    using Renderer::Graphics::RunBrightStarCatalogSelfTest;
    using Renderer::Settings::SmokeBuoyancyMode;
    using Renderer::Settings::SsaoBlurMode;
    using Renderer::Settings::SsaoNoiseMode;
    using Renderer::Settings::SsaoStabilitySettings;
    using Renderer::Settings::UnderwaterSettings;
    using Renderer::Settings::WaterFogSettings;
}
