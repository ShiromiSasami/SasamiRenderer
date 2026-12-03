#pragma once

#include "Common/Graphics/RenderSettings.h"
#include "Renderer/Structures/RendererEnums.h"
#include "Renderer/RayTracing/RayTracingScene.h"
#include "Renderer/Config/SwrtAoDenoiseSettings.h"
#include "Renderer/Config/AutoExposureSettings.h"

namespace SasamiEngine::Renderer::Config
{
    using Common::Graphics::RenderSettings;
    using Common::Graphics::LensFlareRandomness;
    using Common::Graphics::WatercolorSettings;
    using Common::Graphics::GBufferDebugView;
    using Common::Graphics::RenderPathMode;
    using Common::Graphics::RayTracingPerformancePreset;
    using Common::Graphics::AmbientOcclusionMode;
    using Common::Graphics::RuntimeAmbientOcclusionMethod;
    using Common::Graphics::PunctualLightFalloff;
}

namespace SasamiEngine::Renderer { using namespace Config; }
namespace SasamiEngine { using namespace Renderer; }
