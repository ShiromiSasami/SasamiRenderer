#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"

#include <functional>

namespace SasamiEngine::inline Renderer
{
    namespace SkinnedOpaqueDrawUtility
    {
        void ExecuteSkinnedOpaqueDraw(IRhiCommandEncoder* enc,
                                      RenderPipelineStateCache& pipelineStateCache,
                                      RhiPipelineHandle pipeline,
                                      DescriptorHeap& srvHeap,
                                      const std::function<void()>& drawSkinnedCallback);
    }
}
