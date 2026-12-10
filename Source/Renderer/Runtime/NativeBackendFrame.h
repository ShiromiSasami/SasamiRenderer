#pragma once

#include "Renderer/RHI/GraphicsDevice.h"

namespace SasamiEngine::inline Renderer::Runtime
{
    // True when the device draws its whole frame itself through ExecuteBackendFrame instead of
    // running the render-pass graph. Only D3D12 reports supportsFeatureRenderPasses; DirectX 11,
    // Vulkan and OpenGL take the native path.
    //
    // This lives in one place on purpose. Three byte-identical copies used to sit in the anonymous
    // namespaces of Renderer.cpp, RendererFrameGraph.cpp and RendererInitialization.cpp, so any
    // change to the condition meant remembering all three and silently diverged if one was missed.
    inline bool UsesNativeBackendFrame(const IRHIDevice& device)
    {
        const RhiBackendCapabilities& capabilities = device.GetCapabilities();
        return !capabilities.supportsFeatureRenderPasses && capabilities.supportsNativeFrame;
    }
}

namespace SasamiEngine::inline Renderer { using namespace Runtime; }
