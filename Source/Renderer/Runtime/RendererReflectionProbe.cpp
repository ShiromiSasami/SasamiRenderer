// RendererReflectionProbe.cpp
// RP-1/RP-2 reflection probes: the capture queue and sequence as seen from the frame loop (render size,
// face camera, SceneColor copy) and the lighting inputs. The probe list lives in Renderer/GI/
// ReflectionProbeSet, the GPU resources and filtering in ReflectionProbeCapture, the cube / box math in
// ReflectionProbeMath.
#include "Renderer/Runtime/Renderer.h"

#include "Renderer/GI/ReflectionProbeMath.h"
#include "Renderer/Runtime/NativeBackendFrame.h"

#include "Foundation/Tools/DebugOutput.h"

namespace SasamiEngine::Render
{
    bool Renderer::SetReflectionProbeFaceSize(uint32_t faceSize)
    {
        if (faceSize < 16 || faceSize > 512 || (faceSize & (faceSize - 1)) != 0) {
            return false;
        }
        if (faceSize != m_reflectionProbes.FaceSize()) {
            m_reflectionProbes.SetFaceSize(faceSize);
            m_reflectionProbes.InvalidateAll();
        }
        return true;
    }

    bool Renderer::CanCaptureReflectionProbes() const
    {
        return m_device && !UsesNativeBackendFrame(*m_device) && m_settings.renderPathMode == RenderPathMode::Raster &&
               m_reflectionProbe.IsInitialized();
    }

    bool Renderer::StartNextReflectionProbeCapture()
    {
        if (!CanCaptureReflectionProbes() || IsReflectionProbeCapturing()) {
            return false;
        }
        uint32_t slot = 0;
        ReflectionProbeSettings settings;
        if (!m_reflectionProbes.PopNextCapture(slot, settings)) {
            return false;
        }
        // A face size other than the cube array's recreates it; SetReflectionProbeFaceSize has already
        // invalidated and requeued every probe for that case.
        const uint32_t faceSize = m_reflectionProbes.FaceSize();
        if (!m_reflectionProbe.Begin(slot, faceSize)) {
            DebugLog("Renderer::StartNextReflectionProbeCapture: capture could not start.\n");
            return false;
        }
        m_reflectionProbeCapturing = settings;
        m_reflectionProbeFarClip = m_cameraState.GetFarClip();
        m_reflectionProbeSavedWidth = static_cast<UINT>(m_viewport.Width);
        m_reflectionProbeSavedHeight = static_cast<UINT>(m_viewport.Height);
        m_reflectionProbeViewOutput = m_viewOutputEnabled;
        m_reflectionProbeWaitFrames = 0;
        // With the view output on, the UI samples the view texture, so it may only be reallocated where the
        // presenter does it (before the UI references it): ViewportPresenter asks GetViewOutputSizeOverride
        // and resizes to the face size on its next frame. Frames until then are skipped by EndReflectionProbeFrame.
        if (!m_reflectionProbeViewOutput) {
            ApplyRenderSize(faceSize, faceSize);
        }
        return true;
    }

    bool Renderer::GetViewOutputSizeOverride(UINT& width, UINT& height) const
    {
        // A queued capture counts too, so the presenter already asks for the face size on the frame the
        // capture starts and keeps it between the probes of one queue.
        const bool wanted = m_reflectionProbe.IsCapturing() ||
                            (m_reflectionProbes.PendingCount() > 0 && CanCaptureReflectionProbes());
        if (!wanted || !m_viewOutputEnabled) {
            return false;
        }
        width = m_reflectionProbes.FaceSize();
        height = m_reflectionProbes.FaceSize();
        return true;
    }

    void Renderer::BeginReflectionProbeFrame()
    {
        // Swap chain path: the old size comes back here, before BeginFrame (ApplyRenderSize waits for the GPU
        // before releasing what the previous frame referenced). With the view output the presenter restores it.
        if (m_reflectionProbeRestorePending && !m_reflectionProbe.IsCapturing()) {
            m_reflectionProbeRestorePending = false;
            const bool more = m_reflectionProbes.PendingCount() > 0;
            if (!m_reflectionProbeViewOutput && !more && m_reflectionProbeSavedWidth > 0 &&
                m_reflectionProbeSavedHeight > 0) {
                ApplyRenderSize(m_reflectionProbeSavedWidth, m_reflectionProbeSavedHeight);
            }
            if (more) {
                // Next probe straight away; keep the size the user had, not the face size.
                const UINT savedWidth = m_reflectionProbeSavedWidth;
                const UINT savedHeight = m_reflectionProbeSavedHeight;
                if (StartNextReflectionProbeCapture()) {
                    m_reflectionProbeSavedWidth = savedWidth;
                    m_reflectionProbeSavedHeight = savedHeight;
                }
                else if (!m_reflectionProbeViewOutput && savedWidth > 0 && savedHeight > 0) {
                    ApplyRenderSize(savedWidth, savedHeight);
                }
            }
        }
        else if (!IsReflectionProbeCapturing() && m_reflectionProbes.PendingCount() > 0) {
            StartNextReflectionProbeCapture();
        }
        if (!m_reflectionProbe.IsCapturing()) {
            return;
        }
        // The app pushed its own camera before Render; this frame renders the face camera instead.
        const RenderCameraProxy face = ReflectionProbeMath::BuildFaceCameraProxy(
            m_reflectionProbe.CurrentFace(), m_reflectionProbeCapturing.position, m_reflectionProbeCapturing.nearClip,
            m_reflectionProbeFarClip);
        m_cameraState.Update(&face);
    }

    void Renderer::EndReflectionProbeFrame(CommandList* cmdList)
    {
        if (!m_reflectionProbe.IsCapturing()) {
            return;
        }
        const UINT width = static_cast<UINT>(m_viewport.Width);
        const UINT height = static_cast<UINT>(m_viewport.Height);
        const UINT faceSize = m_reflectionProbe.FaceSize();
        if (width != faceSize || height != faceSize) {
            // Still waiting for the presenter's resize (view output), or something else changed the size.
            constexpr uint32_t MAX_WAIT_FRAMES = 30;
            if (++m_reflectionProbeWaitFrames > MAX_WAIT_FRAMES) {
                DebugLog("Renderer::EndReflectionProbeFrame: render size never reached the face size; capture abandoned.\n");
                m_reflectionProbe.Cancel();
                m_reflectionProbeRestorePending = true;
            }
            return;
        }
        const uint32_t slot = m_reflectionProbe.CurrentSlot();
        if (!m_reflectionProbe.CopyFace(cmdList, m_renderTargetPool.GetSceneColorTexture().Get(), width, height)) {
            DebugLog("Renderer::EndReflectionProbeFrame: face copy failed; capture abandoned.\n");
            m_reflectionProbe.Cancel();
            m_reflectionProbeRestorePending = true;
            return;
        }
        if (!m_reflectionProbe.IsCapturing()) {
            m_reflectionProbes.MarkCaptured(slot);
            m_reflectionProbeRestorePending = true;
        }
    }

    void Renderer::FillReflectionProbeInputs(RenderPassLightingData& lighting)
    {
        // Probes stay off while any capture runs: the face frames must not reflect half-written probes.
        ReflectionProbeGpuData data;
        m_reflectionProbes.Pack(m_reflectionProbesEnabled && !IsReflectionProbeCapturing(),
                                m_reflectionProbe.PrefilterMipCount(), data);
        lighting.reflectionProbeCb = m_reflectionProbeConstants.Write(data);
        lighting.reflectionProbesActive = data.header[0] > 0.0f;
        // Always a valid table: DeferredLighting_PS declares t22 whether or not a probe is active. Without
        // an initialized probe it is never sampled (count = 0), so a 2D null SRV stands in.
        lighting.reflectionProbeSrvTable = m_reflectionProbe.IsInitialized() ? m_reflectionProbe.PrefilterSrv()
                                                                              : m_nullTextureSrv;
    }
}
