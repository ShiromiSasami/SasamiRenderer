#include "UIFrameOverlay.h"

#include "IUIRenderBackend.h"

namespace SasamiEngine::inline Application::UI
{
    void UIFrameOverlay::RecordOverlay(const Renderer::RhiOverlayFrameContext& context)
    {
        if (!m_visible || !m_backend || !m_backend->IsInitialized()) {
            return;
        }
        m_backend->RenderDrawData(context);
    }
}
