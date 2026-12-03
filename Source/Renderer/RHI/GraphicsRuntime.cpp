#include "Renderer/RHI/GraphicsDevice.h"
#include "Common/Tools/DebugOutput.h"
#include "Renderer/Backends/DirectX11/Dx11GraphicsDevice.h"
#include "Renderer/Backends/DirectX12/Dx12GraphicsDevice.h"
#include "Renderer/Backends/OpenGL/OpenGLGraphicsDevice.h"
#include "Renderer/Backends/Vulkan/VulkanGraphicsDevice.h"

namespace SasamiEngine::Renderer::RHI
{
    GraphicsRuntime GetBuildDefaultGraphicsRuntime()
    {
#if RHI_DIRECTX12
        return GraphicsRuntime::DirectX12;
#elif RHI_VULKAN
        return GraphicsRuntime::Vulkan;
#elif RHI_DIRECTX11
        return GraphicsRuntime::DirectX11;
#elif RHI_OPENGL
        return GraphicsRuntime::OpenGL;
#else
        return GraphicsRuntime::DirectX12;
#endif
    }

    bool IsGraphicsRuntimeEnabled(GraphicsRuntime runtime)
    {
        switch (runtime) {
        case GraphicsRuntime::DirectX12: return RHI_DIRECTX12 != 0;
        case GraphicsRuntime::Vulkan: return RHI_VULKAN != 0;
        case GraphicsRuntime::DirectX11: return RHI_DIRECTX11 != 0;
        case GraphicsRuntime::OpenGL: return RHI_OPENGL != 0;
        default: return false;
        }
    }

    std::unique_ptr<IRHIDevice> CreateRHIDevice(GraphicsRuntime runtime)
    {
        switch (runtime) {
        case GraphicsRuntime::DirectX12:
#if RHI_DIRECTX12
            return std::make_unique<Backends::DirectX12::Dx12GraphicsDevice>();
#else
            DebugLog("GraphicsRuntime::DirectX12 is disabled by build symbol.\n");
            return nullptr;
#endif
        case GraphicsRuntime::Vulkan:
#if RHI_VULKAN
            return std::make_unique<Backends::Vulkan::VulkanGraphicsDevice>();
#else
            DebugLog("GraphicsRuntime::Vulkan is disabled by build symbol.\n");
#endif
            return nullptr;
        case GraphicsRuntime::DirectX11:
#if RHI_DIRECTX11
            return std::make_unique<Backends::DirectX11::Dx11GraphicsDevice>();
#else
            DebugLog("GraphicsRuntime::DirectX11 is disabled by build symbol.\n");
#endif
            return nullptr;
        case GraphicsRuntime::OpenGL:
#if RHI_OPENGL
            return std::make_unique<Backends::OpenGL::OpenGLGraphicsDevice>();
#else
            DebugLog("GraphicsRuntime::OpenGL is disabled by build symbol.\n");
#endif
            return nullptr;
        default:
            return nullptr;
        }
    }

    const char* GraphicsRuntimeToString(GraphicsRuntime runtime)
    {
        switch (runtime) {
        case GraphicsRuntime::DirectX12: return "DirectX12";
        case GraphicsRuntime::Vulkan: return "Vulkan";
        case GraphicsRuntime::DirectX11: return "DirectX11";
        case GraphicsRuntime::OpenGL: return "OpenGL";
        default: return "Unknown";
        }
    }
}
