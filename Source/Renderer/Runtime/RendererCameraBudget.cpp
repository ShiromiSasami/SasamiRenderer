// RendererCameraBudget.cpp
// Sizes the frame's per-draw camera constant buffer from the shadow configuration and the
// scene's static+skinned draw-item counts. Records no commands and touches neither the
// render graph nor any pass, which is why it is separate from RendererFrameGraph.cpp's
// frame-graph code.
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Passes/PostProcess/BloomRenderer.h"
#include "Renderer/Passes/Geometry/DeferredDecalRenderPass.h"
#include "Renderer/VirtualShadow/VirtualShadowRenderPass.h"

#include <algorithm>
#include <cstddef>
#include <limits>

// windows.h (pulled in transitively by the D3D12 headers) defines min/max as macros, which
// breaks std::min and std::numeric_limits<T>::max(). Same guard as RendererFrameGraph.cpp.
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace SasamiEngine::inline Renderer::Runtime
{
    void RenderEngine::EnsureFrameCameraConstantBuffers(RendererFrameCoordinator::FrameContext& frame)
    {
        const size_t drawItemCount = m_sceneSubmitter.GetDrawItems().size();
        const size_t skinnedDrawItemCount = m_sceneSubmitter.GetSkinnedDrawItems().size();
        // Raster shadow rendering records one draw per directional cascade, then the
        // main scene pass records another draw per item, and every spot shadow and every
        // point-shadow cube face records one more (LightSystem::ExecuteLocalLightShadowPasses;
        // GetLocalShadowViewBudget counts those views, at most the atlas caps). Skinned
        // items go through the same push sequence (see drawSkinnedItems /
        // drawSkinnedShadowItems below) so they need the same per-item budget as static
        // items. VSM directional modes record a second, VSM-only cascade pass, but only for
        // static items (skinned draws have no VSM color/moment pipeline).
        const size_t cameraCbPerItemSlots =
            static_cast<size_t>(LightSystem::kDirectionalCascadeCount) + 1u + m_lightSystem.GetLocalShadowViewBudget();
        const DirectionalShadowMode shadowMode = m_lightSystem.GetDirectionalLightSettings().shadowMode;
        const bool isVsmShadowMode =
            shadowMode == DirectionalShadowMode::Vsm || shadowMode == DirectionalShadowMode::Vsm4;
        const size_t cameraCbVsmSlots = isVsmShadowMode
            ? drawItemCount * static_cast<size_t>(LightSystem::kDirectionalCascadeCount)
            : 0u;
        // The virtual shadow map frame path (`render.vsm frame 1`) draws the static items once per
        // clipmap level it does not skip; reserve every level.
        const size_t cameraCbVirtualShadowSlots = m_passes.virtualShadowRenderPass && IsVirtualShadowFrameEnabled()
            ? drawItemCount * static_cast<size_t>(m_passes.virtualShadowRenderPass->FrameRenderer().Settings().LevelCount())
            : 0u;
        const size_t cameraCbDrawSlots = (drawItemCount + skinnedDrawItemCount) * cameraCbPerItemSlots +
                                         cameraCbVsmSlots + cameraCbVirtualShadowSlots;
        const size_t cameraCbExtraSlots = 9u; // SSAO, sky/fullscreen passes, small pass variations, and the
                                              // virtual-geometry cluster path's one per-frame camera slot.
        // BloomRenderer pushes one CB per down and up step (2 * MAX_MIPS - 1), whether or not it is
        // on this frame, so toggling it never shifts the budget.
        const size_t cameraCbBloomSlots = 2u * static_cast<size_t>(BloomRenderer::MAX_MIPS);
        // AutoExposure pushes one CB for its meter draw; reserved always, like bloom.
        const size_t cameraCbAutoExposureSlots = 1u;
        // DepthSplitRenderPass pushes one CB for its draw; reserved always, like bloom.
        const size_t cameraCbDepthSplitSlots = 1u;
        // DeferredDecalRenderPass pushes one CB per decal; its cap is reserved always, like bloom.
        const size_t cameraCbDecalSlots = DeferredDecalRenderPass::kMaxDecals;
        // ClusterDrawSubmitter::DrawProcedural (render.procmesh) pushes a camera and a material CB;
        // reserved always, like bloom.
        const size_t cameraCbProceduralMeshletSlots = 2u;
        // ClusterDrawSubmitter::DrawPhongTessellation (render.tessellation 2) pushes one camera CB; its
        // per-item material CBs take the main-pass slot the VS loop would have used. Reserved always.
        const size_t cameraCbTessellationMeshletSlots = 1u;
        // LightmapResolveRenderPass (`lightmap mode vis|irr`) pushes one camera CB; reserved always, like bloom.
        const size_t cameraCbLightmapResolveSlots = 1u;
        // Every view recorded this frame pushes its own set (V3-2b-1); PushCameraCB only appends.
        const size_t cameraCbRequired = (cameraCbDrawSlots + cameraCbExtraSlots + cameraCbBloomSlots +
                                         cameraCbAutoExposureSlots + cameraCbDepthSplitSlots + cameraCbDecalSlots +
                                         cameraCbProceduralMeshletSlots + cameraCbTessellationMeshletSlots +
                                         cameraCbLightmapResolveSlots)
                                      * static_cast<size_t>((std::max)(1u, m_frameViewCount));
        const UINT cameraCbRequiredClamped = static_cast<UINT>(
            (std::min)(cameraCbRequired, static_cast<size_t>((std::numeric_limits<UINT>::max)())));
        m_frameCoordinator.EnsureCameraBuffers(frame, cameraCbRequiredClamped);
    }
}
