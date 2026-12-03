#pragma once

namespace SasamiEngine::Common::Graphics
{
    enum class GraphicsRuntime
    {
        DirectX12,
        Vulkan,
        DirectX11,
        OpenGL,
    };
}

namespace SasamiEngine { using namespace Common::Graphics; }
