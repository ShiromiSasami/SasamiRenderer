#pragma once

#include "imgui.h"

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;
}
namespace SasamiEngine::inline Renderer::Runtime { class RenderEngine; }

namespace SasamiEngine::inline Application::Viewport
{
    class ViewportManager;

    // View framework V2: while the editor is shown, the frame is rendered at the dock central
    // node's size into an off-screen texture (Renderer::SetViewOutput) and this draws it as an image
    // over that node and tells the ViewportManager where it is, so the camera aspect, picking,
    // gizmos and overlays follow the node. With the editor hidden, the UI hidden (app.ui hide,
    // debug.record ui=0) or a backend without the copy (native DX11/Vulkan/GL frames), the view
    // is the whole window as before.
    class ViewportPresenter
    {
    public:
        // ImGuiCoordinator background hook: after the dock space, before every window and overlay.
        void DrawBackground(ApplicationCore& app, ImGuiID dockSpaceId);
        bool IsPresenting() const { return m_presenting; }
        // Frames that showed a stretched image because a resize was held back during a drag (V2c).
        unsigned DeferredFrames() const { return m_deferredFrames; }

    private:
        // UE-style "Scene | Game" tab strip over the view's top-left corner. A small undocked window
        // rather than two docked windows, so the dock's central node stays passthrough and clicks on
        // the view still reach picking and the camera (an ImGui window there would capture them).
        void DrawViewTabs(ViewportManager& viewports, ::SasamiEngine::Renderer::Runtime::RenderEngine& renderer, float x, float y);
        // Depth split view: an invisible ImGui window over the divider of one view image, so dragging it
        // moves the divider and the view's picking / camera input (gated on WantCaptureMouse) stay off it.
        void DrawDepthSplitHandle(::SasamiEngine::Renderer::Runtime::RenderEngine& renderer, unsigned slot, float left, float y, float w, float h);

        bool m_presenting = false;
        unsigned m_deferredFrames = 0;
        // Mouse x minus divider x when the divider was grabbed, so the divider does not jump to the cursor.
        float m_depthSplitGrabOffset = 0.0f;
    };
}

namespace SasamiEngine::inline Application { using namespace Viewport; }
