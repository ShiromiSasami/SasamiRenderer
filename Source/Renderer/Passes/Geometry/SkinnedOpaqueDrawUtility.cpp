#include "Renderer/Passes/Geometry/SkinnedOpaqueDrawUtility.h"

namespace SasamiEngine::inline Renderer
{
    namespace SkinnedOpaqueDrawUtility
    {
        void ExecuteSkinnedOpaqueDraw(IRhiCommandEncoder* enc,
                                      RenderPipelineStateCache& pipelineStateCache,
                                      RhiPipelineHandle pipeline,
                                      DescriptorHeap& srvHeap,
                                      const std::function<void()>& drawSkinnedCallback)
        {
            if (!enc || !drawSkinnedCallback) return;

            enc->SetGraphicsPipelineLayout(pipelineStateCache.GetSkinnedRootLayout());
            enc->SetGraphicsPipeline(pipeline);

            // G-Buffer fill only needs the material bindings the draw callback sets;
            // lighting inputs belong to the deferred Lighting pass.
            enc->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(srvHeap));
            enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);

            drawSkinnedCallback();
        }
    }
}
