#include "Renderer/Passes/PostProcess/AutoExposure.h"

#include "d3dx12.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace SasamiEngine::Renderer
{
    namespace
    {
        // One meter row is GRID * 8 B = 128 B; copies to a buffer need a 256 B row pitch.
        constexpr UINT METER_ROW_PITCH = D3D12_TEXTURE_DATA_PITCH_ALIGNMENT;
        constexpr UINT METER_BYTES = METER_ROW_PITCH * AutoExposure::GRID;
        constexpr float MAX_FRAME_SECONDS = 0.1f;

        D3D12_PLACED_SUBRESOURCE_FOOTPRINT MeterFootprint()
        {
            D3D12_PLACED_SUBRESOURCE_FOOTPRINT footprint{};
            footprint.Offset = 0;
            footprint.Footprint.Format = AutoExposure::METER_FORMAT;
            footprint.Footprint.Width = AutoExposure::GRID;
            footprint.Footprint.Height = AutoExposure::GRID;
            footprint.Footprint.Depth = 1;
            footprint.Footprint.RowPitch = METER_ROW_PITCH;
            return footprint;
        }
    }

    bool AutoExposure::EnsureResources(GraphicsDevice& device)
    {
        if (IsReady()) {
            return true;
        }
        Release();

        DescriptorHeapDesc rtvHeapDesc{};
        rtvHeapDesc.NumDescriptors = 1;
        rtvHeapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvHeapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        if (FAILED(device.CreateDescriptorHeap(rtvHeapDesc, m_rtvHeap))) {
            return false;
        }
        m_rtv = m_rtvHeap.GetCPUDescriptorHandleForHeapStart();

        D3D12_HEAP_PROPERTIES defaultHeap{};
        defaultHeap.Type = D3D12_HEAP_TYPE_DEFAULT;
        const D3D12_RESOURCE_DESC meterDesc = CD3DX12_RESOURCE_DESC::Tex2D(
            METER_FORMAT, GRID, GRID, 1, 1, 1, 0, D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET);
        if (FAILED(device.CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &meterDesc,
                                                   D3D12_RESOURCE_STATE_COPY_SOURCE, nullptr, m_meter))) {
            Release();
            return false;
        }
        device.CreateRenderTargetView(m_meter, nullptr, m_rtv);

        D3D12_HEAP_PROPERTIES readbackHeap{};
        readbackHeap.Type = D3D12_HEAP_TYPE_READBACK;
        D3D12_RESOURCE_DESC bufferDesc{};
        bufferDesc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
        bufferDesc.Width = METER_BYTES;
        bufferDesc.Height = 1;
        bufferDesc.DepthOrArraySize = 1;
        bufferDesc.MipLevels = 1;
        bufferDesc.SampleDesc.Count = 1;
        bufferDesc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
        for (UINT i = 0; i < FRAME_SLOTS; ++i) {
            if (FAILED(device.CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &bufferDesc,
                                                       D3D12_RESOURCE_STATE_COPY_DEST, nullptr, m_readback[i]))) {
                Release();
                return false;
            }
            // Readback buffers may stay mapped for their lifetime (D3D12 docs, ID3D12Resource::Map).
            const D3D12_RANGE readRange{ 0, static_cast<SIZE_T>(METER_BYTES) };
            if (FAILED(m_readback[i]->Map(0, &readRange, &m_mapped[i])) || !m_mapped[i]) {
                Release();
                return false;
            }
        }
        return true;
    }

    void AutoExposure::Release()
    {
        for (UINT i = 0; i < FRAME_SLOTS; ++i) {
            if (m_mapped[i]) {
                const D3D12_RANGE noWrite{ 0, 0 };
                m_readback[i]->Unmap(0, &noWrite);
                m_mapped[i] = nullptr;
            }
            m_readback[i].Reset();
            m_slotWritten[i] = false;
        }
        m_meter.Reset();
        m_rtvHeap.Reset();
        m_rtv = {};
    }

    void AutoExposure::Reset()
    {
        m_hasExposure = false;
        m_hasLastTime = false;
        for (bool& written : m_slotWritten) {
            written = false;
        }
    }

    void AutoExposure::ReadAndAdapt(UINT backIndex, const AutoExposureSettings& settings)
    {
        const auto now = std::chrono::steady_clock::now();
        float dt = 0.0f;
        if (m_hasLastTime) {
            dt = std::chrono::duration<float>(now - m_lastTime).count();
            dt = (std::clamp)(dt, 0.0f, MAX_FRAME_SECONDS);
        }
        m_lastTime = now;
        m_hasLastTime = true;

        if (backIndex >= FRAME_SLOTS || !m_slotWritten[backIndex] || !m_mapped[backIndex]) {
            return;
        }
        // BeginFrame waited on this slot's fence, so the copy recorded FRAME_SLOTS frames ago is done.
        const auto* bytes = static_cast<const unsigned char*>(m_mapped[backIndex]);
        double sumLog = 0.0;
        double count = 0.0;
        for (UINT y = 0; y < GRID; ++y) {
            const auto* row = reinterpret_cast<const float*>(bytes + static_cast<size_t>(y) * METER_ROW_PITCH);
            for (UINT x = 0; x < GRID; ++x) {
                const float tileSum = row[x * 2u + 0u];
                const float tileCount = row[x * 2u + 1u];
                if (std::isfinite(tileSum) && std::isfinite(tileCount) && tileCount > 0.0f) {
                    sumLog += tileSum;
                    count += tileCount;
                }
            }
        }
        if (count <= 0.0) {
            return;
        }

        const float averageLuminance = static_cast<float>(std::exp(sumLog / count));
        const float minExposure = (std::max)(settings.minExposure, 1.0e-6f);
        const float maxExposure = (std::max)(settings.maxExposure, minExposure);
        const float key = settings.key * std::exp2(settings.compensationEv);
        const float target = (std::clamp)(key / (std::max)(averageLuminance, 1.0e-6f), minExposure, maxExposure);

        m_averageLuminance = averageLuminance;
        m_sampleCount = static_cast<float>(count);
        m_targetExposure = target;
        ++m_readCount;
        if (!m_hasExposure) {
            m_exposure = target;
            m_hasExposure = true;
            return;
        }
        // Exponential approach, frame-rate independent (UE eye adaptation, "exponential" type).
        const float blend = 1.0f - std::exp(-dt * (std::max)(settings.speed, 0.0f));
        m_exposure += (target - m_exposure) * blend;
        m_exposure = (std::clamp)(m_exposure, minExposure, maxExposure);
    }

    bool AutoExposure::Record(CommandList& cmdList,
                              GpuDescriptorHandle sceneColorSrv,
                              RenderPipelineStateCache& pipelineStateCache,
                              RendererFrameCoordinator& frameCoordinator,
                              RendererFrameCoordinator::FrameContext& frame,
                              UINT backIndex)
    {
        if (!IsReady() || backIndex >= FRAME_SLOTS) {
            return false;
        }

        {
            const ResourceBarrier barrier = CD3DX12_RESOURCE_BARRIER::Transition(
                m_meter.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET);
            cmdList.ResourceBarrier(1, &barrier);
        }

        const Viewport viewport{ 0.0f, 0.0f, static_cast<float>(GRID), static_cast<float>(GRID), 0.0f, 1.0f };
        const Rect scissor{ 0, 0, static_cast<LONG>(GRID), static_cast<LONG>(GRID) };
        cmdList.RSSetViewports(1, &viewport);
        cmdList.RSSetScissorRects(1, &scissor);
        cmdList.OMSetRenderTargets(1, &m_rtv, FALSE, nullptr);
        cmdList.SetPipelineState(pipelineStateCache.GetAutoExposureMeterPipelineState());
        cmdList.SetGraphicsRootDescriptorTable(0, sceneColorSrv);

        // Same CB shape as the tone map pass: extra0 (offset 128) is u_meterParams.
        const float unusedMatrix[16] = {};
        const float params[4] = {
            static_cast<float>(GRID),
            static_cast<float>(SAMPLES_PER_TILE_AXIS),
            0.0f,
            0.0f
        };
        const D3D12_GPU_VIRTUAL_ADDRESS cb =
            frameCoordinator.PushCameraCB(frame, unusedMatrix, unusedMatrix, params, nullptr, nullptr);
        if (cb != 0) {
            cmdList.SetGraphicsRootConstantBufferView(2, cb);
        }
        cmdList.IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        cmdList.DrawInstanced(3u, 1u, 0u, 0u);

        {
            const ResourceBarrier barrier = CD3DX12_RESOURCE_BARRIER::Transition(
                m_meter.Get(), D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_SOURCE);
            cmdList.ResourceBarrier(1, &barrier);
        }

        const CD3DX12_TEXTURE_COPY_LOCATION dst(m_readback[backIndex].Get(), MeterFootprint());
        const CD3DX12_TEXTURE_COPY_LOCATION src(m_meter.Get(), 0);
        cmdList.Get()->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
        m_slotWritten[backIndex] = true;
        return true;
    }
}
