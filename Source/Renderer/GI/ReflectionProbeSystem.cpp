// ReflectionProbeSystem.cpp
// RP-1/RP-2 reflection probes: the capture queue and sequence as seen from the frame loop (render size,
// face camera, SceneColor copy) and the lighting inputs. The probe list lives in ReflectionProbeSet, the GPU
// resources and filtering in ReflectionProbeCapture, the cube / box math in ReflectionProbeMath.
#include "Renderer/GI/ReflectionProbeSystem.h"

#include "Renderer/GI/ReflectionProbeMath.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

#include "Common/Tools/DebugOutput.h"

namespace SasamiEngine::Renderer
{
    bool ReflectionProbeSystem::Initialize(IRHIDevice& device, ReflectionProbeCapture::SrvAllocFn srvAlloc,
                                           DescriptorHeap* srvHeap)
    {
        return m_capture.Initialize(device, std::move(srvAlloc), srvHeap) && m_constants.Initialize(device);
    }

    bool ReflectionProbeSystem::SetFaceSize(uint32_t faceSize)
    {
        if (faceSize < 16 || faceSize > 512 || (faceSize & (faceSize - 1)) != 0) {
            return false;
        }
        if (faceSize != m_probes.FaceSize()) {
            m_probes.SetFaceSize(faceSize);
            m_probes.InvalidateAll();
        }
        return true;
    }

    bool ReflectionProbeSystem::StartNextCapture(const FrameView& view, const ApplyRenderSizeFn& applyRenderSize)
    {
        if (!CanCapture(view.canCapture) || IsCapturing()) {
            return false;
        }
        uint32_t slot = 0;
        ReflectionProbeSettings settings;
        if (!m_probes.PopNextCapture(slot, settings)) {
            return false;
        }
        // A face size other than the cube array's recreates it; SetFaceSize has already invalidated and
        // requeued every probe for that case.
        const uint32_t faceSize = m_probes.FaceSize();
        if (!m_capture.Begin(slot, faceSize)) {
            DebugLog("Renderer::StartNextReflectionProbeCapture: capture could not start.\n");
            return false;
        }
        m_capturing = settings;
        m_farClip = view.farClip;
        m_savedWidth = view.width;
        m_savedHeight = view.height;
        m_viewOutput = view.viewOutputEnabled;
        m_waitFrames = 0;
        // With the view output on, the UI samples the view texture, so it may only be reallocated where the
        // presenter does it (before the UI references it): ViewportPresenter asks GetViewOutputSizeOverride
        // and resizes to the face size on its next frame. Frames until then are skipped by EndFrame.
        if (!m_viewOutput) {
            applyRenderSize(faceSize, faceSize);
        }
        return true;
    }

    bool ReflectionProbeSystem::GetViewOutputSizeOverride(bool canCapture, bool viewOutputEnabled, UINT& width,
                                                          UINT& height) const
    {
        // A queued capture counts too, so the presenter already asks for the face size on the frame the
        // capture starts and keeps it between the probes of one queue.
        const bool wanted = m_capture.IsCapturing() || (m_probes.PendingCount() > 0 && CanCapture(canCapture));
        if (!wanted || !viewOutputEnabled) {
            return false;
        }
        width = m_probes.FaceSize();
        height = m_probes.FaceSize();
        return true;
    }

    bool ReflectionProbeSystem::BeginFrame(const FrameView& view, const ApplyRenderSizeFn& applyRenderSize,
                                           RenderCameraProxy& faceCamera)
    {
        // Swap chain path: the old size comes back here, before BeginFrame (ApplyRenderSize waits for the GPU
        // before releasing what the previous frame referenced). With the view output the presenter restores it.
        if (m_restorePending && !m_capture.IsCapturing()) {
            m_restorePending = false;
            const bool more = m_probes.PendingCount() > 0;
            if (!m_viewOutput && !more && m_savedWidth > 0 && m_savedHeight > 0) {
                applyRenderSize(m_savedWidth, m_savedHeight);
            }
            if (more) {
                // Next probe straight away; keep the size the user had, not the face size.
                const UINT savedWidth = m_savedWidth;
                const UINT savedHeight = m_savedHeight;
                if (StartNextCapture(view, applyRenderSize)) {
                    m_savedWidth = savedWidth;
                    m_savedHeight = savedHeight;
                }
                else if (!m_viewOutput && savedWidth > 0 && savedHeight > 0) {
                    applyRenderSize(savedWidth, savedHeight);
                }
            }
        }
        else if (!IsCapturing() && m_probes.PendingCount() > 0) {
            StartNextCapture(view, applyRenderSize);
        }
        if (!m_capture.IsCapturing()) {
            return false;
        }
        // The app pushed its own camera before Render; this frame renders the face camera instead.
        faceCamera = ReflectionProbeMath::BuildFaceCameraProxy(m_capture.CurrentFace(), m_capturing.position,
                                                               m_capturing.nearClip, m_farClip);
        return true;
    }

    void ReflectionProbeSystem::EndFrame(CommandList* cmdList, ID3D12Resource* sceneColor, UINT width, UINT height)
    {
        if (!m_capture.IsCapturing()) {
            return;
        }
        const UINT faceSize = m_capture.FaceSize();
        if (width != faceSize || height != faceSize) {
            // Still waiting for the presenter's resize (view output), or something else changed the size.
            constexpr uint32_t MAX_WAIT_FRAMES = 30;
            if (++m_waitFrames > MAX_WAIT_FRAMES) {
                DebugLog("Renderer::EndReflectionProbeFrame: render size never reached the face size; capture abandoned.\n");
                m_capture.Cancel();
                m_restorePending = true;
            }
            return;
        }
        const uint32_t slot = m_capture.CurrentSlot();
        if (!m_capture.CopyFace(cmdList, sceneColor, width, height)) {
            DebugLog("Renderer::EndReflectionProbeFrame: face copy failed; capture abandoned.\n");
            m_capture.Cancel();
            m_restorePending = true;
            return;
        }
        if (!m_capture.IsCapturing()) {
            m_probes.MarkCaptured(slot);
            m_restorePending = true;
        }
    }

    void ReflectionProbeSystem::FillLightingInputs(RenderPassLightingData& lighting, GpuDescriptorHandle nullSrv)
    {
        // Probes stay off while any capture runs: the face frames must not reflect half-written probes.
        ReflectionProbeGpuData data;
        m_probes.Pack(m_enabled && !IsCapturing(), m_capture.PrefilterMipCount(), data);
        lighting.reflectionProbeCb = m_constants.Write(data);
        lighting.reflectionProbesActive = data.header[0] > 0.0f;
        // Always a valid table: DeferredLighting_PS declares t22 whether or not a probe is active. Without
        // an initialized probe it is never sampled (count = 0), so a 2D null SRV stands in.
        lighting.reflectionProbeSrvTable = m_capture.IsInitialized() ? m_capture.PrefilterSrv() : nullSrv;
    }
}
