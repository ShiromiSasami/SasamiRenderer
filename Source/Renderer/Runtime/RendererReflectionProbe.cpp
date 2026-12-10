// RendererReflectionProbe.cpp
// RP-1/RP-2 reflection probes: hands the frame loop's state (render size, camera, view output, SceneColor)
// to ReflectionProbeSystem (Renderer/GI), which owns the probe list, the capture and its sequence.
#include "Renderer/Runtime/Renderer.h"

#include "Renderer/Runtime/NativeBackendFrame.h"

namespace SasamiEngine::inline Renderer::Runtime
{
    bool RenderEngine::CanCaptureReflectionProbes() const
    {
        return m_device && !UsesNativeBackendFrame(*m_device) && m_settings.renderPathMode == RenderPathMode::Raster;
    }

    bool RenderEngine::GetViewOutputSizeOverride(UINT& width, UINT& height) const
    {
        return m_reflectionProbes.GetViewOutputSizeOverride(CanCaptureReflectionProbes(), m_viewOutputEnabled, width,
                                                            height);
    }

    void RenderEngine::BeginReflectionProbeFrame()
    {
        ReflectionProbeSystem::FrameView view;
        view.canCapture = CanCaptureReflectionProbes();
        // Output size: the restore goes through ApplyRenderSize, which applies the render scale again.
        view.width = m_outputWidth;
        view.height = m_outputHeight;
        view.viewOutputEnabled = m_viewOutputEnabled;
        view.farClip = m_cameraState.GetFarClip();
        RenderCameraProxy face;
        if (m_reflectionProbes.BeginFrame(view, [this](UINT width, UINT height) { ApplyRenderSize(width, height); },
                                          face)) {
            m_cameraState.Update(&face);
        }
    }

    void RenderEngine::EndReflectionProbeFrame(CommandList* cmdList)
    {
        m_reflectionProbes.EndFrame(cmdList, m_renderTargetPool.GetSceneColorTexture().Get(),
                                    static_cast<UINT>(m_viewport.Width), static_cast<UINT>(m_viewport.Height));
    }
}
