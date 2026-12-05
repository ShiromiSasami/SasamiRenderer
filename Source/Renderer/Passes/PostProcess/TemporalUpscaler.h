#pragma once

#include "Renderer/Graphics/RenderSettings.h"
#include "Renderer/RHI/GraphicsDevice.h"

#include <functional>
#include <memory>
#include <string>

namespace SasamiEngine::Renderer
{
    // Inputs every temporal upscaler SDK (FSR, XeSS, DLSS) takes; the conventions are the ones
    // Docs/Notes/temporal-upscaling-prereqs.md set up for them.
    struct TemporalUpscalerDispatch
    {
        ID3D12GraphicsCommandList* cmdList = nullptr;
        // Render size, all in PIXEL_SHADER_RESOURCE (the SDKs restore the state they found).
        ID3D12Resource* color = nullptr;          // linear HDR SceneColor
        ID3D12Resource* depth = nullptr;          // reverse-Z (near 1, far 0)
        ID3D12Resource* motionVectors = nullptr;  // RG = previous UV - current unjittered UV
        // Output size, UNORDERED_ACCESS.
        ID3D12Resource* output = nullptr;
        UINT renderWidth = 0;
        UINT renderHeight = 0;
        UINT outputWidth = 0;
        UINT outputHeight = 0;
        float jitterPixels[2] = {};  // render pixels, the offset ApplyJitter put on the projection
        float frameTimeMs = 0.0f;
        float nearClip = 0.0f;
        float farClip = 0.0f;
        float fovY = 0.0f;           // radians
        bool reset = false;          // history is not a previous frame of this view
    };

    // One SDK. The context is created for one render / output size pair; TemporalUpscaler re-creates
    // it (GPU idle) when either changes.
    class ITemporalUpscalerBackend
    {
    public:
        virtual ~ITemporalUpscalerBackend() = default;
        virtual bool CreateContext(ID3D12Device* device, UINT renderWidth, UINT renderHeight, UINT outputWidth,
                                   UINT outputHeight, std::string& error) = 0;
        virtual bool Dispatch(const TemporalUpscalerDispatch& inputs, std::string& error) = 0;
    };

    // AMD FSR through the FidelityFX API (FsrTemporalUpscaler.cpp). Loads the SDK DLL from the exe
    // folder; when it or the headers are missing, CreateContext fails with an error saying so.
    std::unique_ptr<ITemporalUpscalerBackend> CreateFsrTemporalUpscalerBackend();

    // Runs the selected SDK on SceneColor before the tone map and owns its output-size target
    // (RGBA16F, PIXEL_SHADER_RESOURCE between frames), which the tone map then samples instead of
    // SceneColor. DX12 only (debt, same as the inputs it consumes). Context creation, failures and
    // SDK switches go to the log; GetStatus() carries the last one for render.upscaler.
    class TemporalUpscaler
    {
    public:
        using SrvAllocFn = std::function<bool(UINT count, CpuDescriptorHandle& outCpu, GpuDescriptorHandle& outGpu)>;

        TemporalUpscaler();
        ~TemporalUpscaler();

        // Once per frame before recording. kind None (or sizes 0) turns it off. Returns whether
        // Record should run this frame. Waits for the GPU only when the SDK or a size changes.
        bool Prepare(GraphicsDevice& device, const SrvAllocFn& allocateSrv, TemporalUpscalerKind kind,
                     UINT renderWidth, UINT renderHeight, UINT outputWidth, UINT outputHeight);
        // inputs.output / outputWidth / outputHeight are filled here. False leaves the output untouched
        // (the caller tone maps SceneColor instead).
        bool Record(TemporalUpscalerDispatch inputs);

        GpuDescriptorHandle GetOutputSrv() const { return m_outputSrv; }
        const std::string& GetStatus() const { return m_status; }

    private:
        void SetStatus(const std::string& status);

        std::unique_ptr<ITemporalUpscalerBackend> m_backend;
        TemporalUpscalerKind m_kind = TemporalUpscalerKind::None;
        UINT m_contextSize[4] = {};
        bool m_contextReady = false;
        // Kind and sizes whose context creation failed: not retried every frame.
        bool m_failed = false;
        // Record succeeded in the previous / this frame: the SDK history continues only across consecutive
        // frames (after none -> fsr or a skipped frame its history is older than the motion vectors).
        bool m_recordedLastFrame = false;
        bool m_recordedThisFrame = false;

        Resource m_output;
        CpuDescriptorHandle m_outputSrvCpu{};
        GpuDescriptorHandle m_outputSrv{};
        bool m_outputSrvAllocated = false;
        UINT m_outputWidth = 0;
        UINT m_outputHeight = 0;
        std::string m_status = "off";
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
