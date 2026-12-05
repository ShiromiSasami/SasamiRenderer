#pragma once

namespace SasamiEngine::Renderer::Graphics
{
    enum class GraphicsRuntime
    {
        DirectX12,
        Vulkan,
        DirectX11,
        OpenGL,
    };
}

namespace SasamiEngine { using namespace Renderer::Graphics; }
