#pragma once

#include "Renderer/GI/ReflectionProbeCapture.h"
#include "Renderer/GI/ReflectionProbeConstantRing.h"
#include "Renderer/GI/ReflectionProbeSet.h"
#include "Renderer/Scene/RenderCameraProxy.h"

#include <cstdint>
#include <functional>

namespace SasamiEngine::Renderer
{
    struct RenderPassLightingData;

    // RP-1/RP-2 reflection probes as the frame loop sees them: the probe list (ReflectionProbeSet), the GPU
    // capture (ReflectionProbeCapture), the per-frame constants (ReflectionProbeConstantRing) and the capture
    // queue / sequence state. The renderer calls BeginFrame before and EndFrame after a recorded view and
    // passes in what the system needs from it (render size, camera far clip, view output, a resize callback).
    //
    // Queued captures run one at a time: a capture switches the render size to faceSize^2 and renders six
    // frames with the cube-face cameras (the screen shows them meanwhile), copies each SceneColor into the
    // capture cube, prefilters it into the probe's cube-array slot, and restores the size on the frame after.
    // DX12 raster path only (elsewhere nothing captures).
    class ReflectionProbeSystem
    {
    public:
        using ApplyRenderSizeFn = std::function<void(UINT width, UINT height)>;

        // Renderer state read at the start of a frame.
        struct FrameView
        {
            bool canCapture = false;          // DX12 swap chain path, raster render path
            UINT width = 0;                   // current render size
            UINT height = 0;
            bool viewOutputEnabled = false;   // the UI samples the view texture (ViewportPresenter resizes it)
            float farClip = 500.0f;           // far clip of the app's camera this frame
        };

        // Only the null probe cube SRV and the constant ring here; the cubes and filter PSOs come with the
        // first capture.
        bool Initialize(IRHIDevice& device, ReflectionProbeCapture::SrvAllocFn srvAlloc, DescriptorHeap* srvHeap);

        // Edit the list here; changes queue captures, serviced by BeginFrame.
        ReflectionProbeSet& Probes() { return m_probes; }
        const ReflectionProbeSet& Probes() const { return m_probes; }
        const ReflectionProbeCapture& Capture() const { return m_capture; }
        // Shared capture resolution (power of two 16..512); a change invalidates and requeues every probe.
        bool SetFaceSize(uint32_t faceSize);
        void SetEnabled(bool enabled) { m_enabled = enabled; }
        bool IsEnabled() const { return m_enabled; }
        bool IsCapturing() const { return m_capture.IsCapturing() || m_restorePending; }

        // True while a capture needs the view output at a fixed size (the face size).
        bool GetViewOutputSizeOverride(bool canCapture, bool viewOutputEnabled, UINT& width, UINT& height) const;
        // Before the frame: restores the render size after a capture or starts the next queued one. Returns
        // true with faceCamera set when this frame renders a probe face instead of the app's camera.
        bool BeginFrame(const FrameView& view, const ApplyRenderSizeFn& applyRenderSize, RenderCameraProxy& faceCamera);
        // After a recorded view: copies sceneColor (width x height) into the current face.
        void EndFrame(CommandList* cmdList, ID3D12Resource* sceneColor, UINT width, UINT height);
        // Probe constants and the cube-array table for DeferredLighting (nullSrv when no probe is initialized).
        void FillLightingInputs(RenderPassLightingData& lighting, GpuDescriptorHandle nullSrv);

    private:
        bool CanCapture(bool canCapture) const { return canCapture && m_capture.IsInitialized(); }
        bool StartNextCapture(const FrameView& view, const ApplyRenderSizeFn& applyRenderSize);

        ReflectionProbeSet m_probes;
        ReflectionProbeCapture m_capture;
        ReflectionProbeConstantRing m_constants;
        bool m_enabled = true;
        ReflectionProbeSettings m_capturing;   // settings of the running capture
        float m_farClip = 500.0f;
        UINT m_savedWidth = 0;
        UINT m_savedHeight = 0;
        bool m_restorePending = false;
        // The capture started with the view output on: ViewportPresenter resizes the view targets (through
        // GetViewOutputSizeOverride), the renderer never does it from inside Render.
        bool m_viewOutput = false;
        uint32_t m_waitFrames = 0;
    };
}

namespace SasamiEngine { using namespace Renderer; }
