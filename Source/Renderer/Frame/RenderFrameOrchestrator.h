#pragma once

#include "Renderer/RHI/GraphicsDevice.h"

namespace SasamiEngine::inline Renderer::Frame
{
    class RendererFrameCoordinator;

    class RenderFrameOrchestrator
    {
    public:
        static bool SubmitAndPresent(IRHIDevice& device,
                                     RendererFrameCoordinator& frameCoordinator,
                                     CommandList* cmdList,
                                     UINT frameIndex);
    };
}

namespace SasamiEngine::inline Renderer { using namespace Frame; }
