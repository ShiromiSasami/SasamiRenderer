#pragma once

#include "Renderer/Graphics/RenderSettings.h"
#include "Renderer/Structures/RendererEnums.h"
#include "Renderer/RayTracing/RayTracingScene.h"
#include "Renderer/Config/SwrtAoDenoiseSettings.h"
#include "Renderer/Config/AutoExposureSettings.h"

namespace SasamiEngine::Renderer::Config
{
    using Renderer::Graphics::RenderSettings;
    using Renderer::Graphics::LensFlareRandomness;
    using Renderer::Graphics::WatercolorSettings;
    using Renderer::Graphics::GBufferDebugView;
    using Renderer::Graphics::RenderPathMode;
    using Renderer::Graphics::RayTracingPerformancePreset;
    using Renderer::Graphics::AmbientOcclusionMode;
    using Renderer::Graphics::RuntimeAmbientOcclusionMethod;
    using Renderer::Graphics::PunctualLightFalloff;
}

namespace SasamiEngine::Renderer { using namespace Config; }
namespace SasamiEngine { using namespace Renderer; }
