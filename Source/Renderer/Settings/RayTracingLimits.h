#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Settings
{
    static constexpr uint32_t kMinRayTracingBounceCount = 1u;
    static constexpr uint32_t kDefaultRayTracingBounceCount = 2u;
    static constexpr uint32_t kMaxRayTracingBounceCount = 8u;
    static constexpr uint32_t kMinRayTracingSamplesPerPixel = 1u;
    static constexpr uint32_t kDefaultRayTracingSamplesPerPixel = 1u;
    static constexpr uint32_t kMaxRayTracingSamplesPerPixel = 64u;
}
