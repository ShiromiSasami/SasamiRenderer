#include "Renderer/Passes/PostProcess/TemporalUpscaler.h"
import Sasami.Common;
#include "d3dx12.h"

#include <algorithm>
#include <iterator>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        const char* KindName(TemporalUpscalerKind kind)
        {
            switch (kind) {
            case TemporalUpscalerKind::Fsr: return "fsr";
            case TemporalUpscalerKind::Taa: return "taa";
            default: return "none";
            }
        }
    }

    TemporalUpscaler::TemporalUpscaler() = default;
    TemporalUpscaler::~TemporalUpscaler() = default;

    void TemporalUpscaler::SetStatus(const std::string& status)
    {
        if (status != m_status) {
            m_status = status;
            DebugLog(("TemporalUpscaler: " + status + "\n").c_str());
        }
    }

    bool TemporalUpscaler::Prepare(GraphicsDevice& device, const SrvAllocFn& allocateSrv, TemporalUpscalerKind kind,
                                   UINT renderWidth, UINT renderHeight, UINT outputWidth, UINT outputHeight)
    {
        m_recordedLastFrame = m_recordedThisFrame;
        m_recordedThisFrame = false;
        if (kind == TemporalUpscalerKind::None || renderWidth == 0u || renderHeight == 0u || outputWidth == 0u ||
            outputHeight == 0u) {
            // Turning it off and on again retries a context that failed.
            m_failed = false;
            SetStatus("off");
            return false;
        }

        const UINT size[4] = { renderWidth, renderHeight, outputWidth, outputHeight };
        const bool sameSize = std::equal(std::begin(size), std::end(size), std::begin(m_contextSize));
        if (kind != m_kind || !sameSize) {
            // The old context (and output) may still be referenced by frames in flight.
            device.WaitForGPU();
            if (kind != m_kind) {
                m_backend.reset();
                m_kind = kind;
            }
            std::copy(std::begin(size), std::end(size), std::begin(m_contextSize));
            m_contextReady = false;
            m_failed = false;
        }
        if (m_failed) {
            return false;
        }

        if (!m_output.IsValid() || m_outputWidth != outputWidth || m_outputHeight != outputHeight) {
            m_output.Reset();
            m_outputWidth = 0u;
            m_outputHeight = 0u;
            D3D12_HEAP_PROPERTIES heapProps{};
            heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
            const D3D12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(
                DXGI_FORMAT_R16G16B16A16_FLOAT, outputWidth, outputHeight, 1, 1, 1, 0,
                D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
            if (FAILED(device.CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &desc,
                                                       D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, nullptr, m_output))) {
                m_failed = true;
                SetStatus("failed: output target creation");
                return false;
            }
            // One slot from the shared bump allocator, taken once and rewritten on resize.
            if (!m_outputSrvAllocated) {
                if (!allocateSrv || !allocateSrv(1u, m_outputSrvCpu, m_outputSrv)) {
                    m_output.Reset();
                    m_failed = true;
                    SetStatus("failed: no SRV slot for the output");
                    return false;
                }
                m_outputSrvAllocated = true;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MipLevels = 1;
            device.CreateShaderResourceView(m_output, &srvDesc, m_outputSrvCpu);
            m_outputWidth = outputWidth;
            m_outputHeight = outputHeight;
        }

        if (!m_contextReady) {
            if (!m_backend) {
                m_backend = kind == TemporalUpscalerKind::Taa ? CreateTaaTemporalUpscalerBackend()
                                                              : CreateFsrTemporalUpscalerBackend();
            }
            SetStatus(std::string("creating ") + KindName(kind) + " context render " + std::to_string(renderWidth) +
                      "x" + std::to_string(renderHeight) + " output " + std::to_string(outputWidth) + "x" +
                      std::to_string(outputHeight));
            std::string error;
            if (!m_backend->CreateContext(device.GetDevice(), renderWidth, renderHeight, outputWidth, outputHeight,
                                          error)) {
                m_failed = true;
                SetStatus(std::string("failed: ") + KindName(kind) + " " + error);
                return false;
            }
            m_contextReady = true;
        }
        // Also after none -> same kind, which keeps the context.
        SetStatus(std::string("ready ") + KindName(kind));
        return true;
    }

    bool TemporalUpscaler::Record(TemporalUpscalerDispatch inputs)
    {
        if (!m_contextReady || !m_backend || !m_output.IsValid() || !inputs.cmdList || !inputs.color ||
            !inputs.depth || !inputs.motionVectors) {
            return false;
        }
        inputs.output = m_output.Get();
        inputs.outputWidth = m_outputWidth;
        inputs.outputHeight = m_outputHeight;
        inputs.reset = inputs.reset || !m_recordedLastFrame;

        const D3D12_RESOURCE_BARRIER toUav = CD3DX12_RESOURCE_BARRIER::Transition(
            m_output.Get(), D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
        inputs.cmdList->ResourceBarrier(1, &toUav);
        std::string error;
        const bool ok = m_backend->Dispatch(inputs, error);
        const D3D12_RESOURCE_BARRIER toSrv = CD3DX12_RESOURCE_BARRIER::Transition(
            m_output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE);
        inputs.cmdList->ResourceBarrier(1, &toSrv);
        if (!ok) {
            // Stops until the SDK or a size changes, so a failing SDK is logged once, not every frame.
            m_failed = true;
            SetStatus(std::string("failed: ") + KindName(m_kind) + " " + error);
        }
        m_recordedThisFrame = ok;
        return ok;
    }
}
