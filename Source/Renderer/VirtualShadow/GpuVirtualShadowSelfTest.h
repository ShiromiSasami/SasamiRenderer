#pragma once

#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::Renderer::VirtualShadow
{
    // `render.vsm gpu [w h]`: marks and allocates the pages of the synthetic ground view on the GPU
    // (GpuVirtualShadowPageBuilder) and compares with the CPU reference, with the default pool and a
    // 64-page pool that overflows. Blocks until the GPU is idle. DX12 only.
    std::string RunGpuVirtualShadowCheck(IRhiDevice& device, uint32_t width, uint32_t height);
}

namespace SasamiEngine { using namespace Renderer; }
