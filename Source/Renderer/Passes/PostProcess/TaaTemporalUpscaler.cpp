// TaaTemporalUpscaler.cpp
// The renderer's own temporal anti-aliasing (Karis 2014 + Salvi 2016 variance clip, TemporalAA_CS.hlsl)
// behind ITemporalUpscalerBackend, selected with render.upscaler taa. Same inputs and output as the FSR
// backend, no SDK: one compute dispatch that also keeps its own output-size history (two RGBA16F textures,
// ping-ponged). DX12 only (debt, like the inputs it consumes); the shader has no API-specific parts.
#include "Renderer/Passes/PostProcess/TemporalUpscaler.h"

#include "Renderer/Resources/ShaderCompilationService.h"
import Sasami.Common;
#include "d3dx12.h"

#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        using Microsoft::WRL::ComPtr;

        struct TaaConstants
        {
            float renderSize[2];
            float outputSize[2];
            float jitterUv[2];
            float reset;
            float currentWeight;
        };
        constexpr UINT TAA_CONSTANT_COUNT = sizeof(TaaConstants) / 4u;
        // Karis 2014 blends with about 0.04..0.1 of the current frame; 0.1 settles within a few frames.
        constexpr float CURRENT_WEIGHT = 0.1f;
        constexpr DXGI_FORMAT HISTORY_FORMAT = DXGI_FORMAT_R16G16B16A16_FLOAT;
        // t0-t3, u0-u1 per dispatch; 16 dispatches in flight (4 frames x up to 4 split views).
        constexpr UINT DESCRIPTORS_PER_DISPATCH = 6u;
        constexpr UINT RING_SLOTS = 16u;
        constexpr D3D12_RESOURCE_STATES ALL_SHADER_RESOURCE =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;

        DXGI_FORMAT SrvFormat(ID3D12Resource* resource)
        {
            // SceneDepth is R32_TYPELESS (D32 depth view); the others carry their real format.
            const DXGI_FORMAT format = resource->GetDesc().Format;
            return format == DXGI_FORMAT_R32_TYPELESS ? DXGI_FORMAT_R32_FLOAT : format;
        }

        class TaaTemporalUpscalerBackend final : public ITemporalUpscalerBackend
        {
        public:
            bool CreateContext(ID3D12Device* device, UINT, UINT, UINT outputWidth, UINT outputHeight,
                               std::string& error) override
            {
                m_historyValid = false;
                if (!device) {
                    error = "no device";
                    return false;
                }
                m_device = device;
                if (!m_pipeline && !CreatePipeline(error)) {
                    return false;
                }
                // TemporalUpscaler waited for the GPU before asking for a new context.
                for (ComPtr<ID3D12Resource>& history : m_history) {
                    history.Reset();
                    D3D12_HEAP_PROPERTIES heapProps{};
                    heapProps.Type = D3D12_HEAP_TYPE_DEFAULT;
                    const D3D12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Tex2D(
                        HISTORY_FORMAT, outputWidth, outputHeight, 1, 1, 1, 0,
                        D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
                    if (FAILED(device->CreateCommittedResource(&heapProps, D3D12_HEAP_FLAG_NONE, &desc,
                                                               D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr,
                                                               IID_PPV_ARGS(&history)))) {
                        error = "history target creation";
                        return false;
                    }
                }
                return true;
            }

            bool Dispatch(const TemporalUpscalerDispatch& inputs, std::string& error) override
            {
                if (!m_pipeline || !m_history[0] || !m_history[1]) {
                    error = "no TAA context";
                    return false;
                }
                ID3D12GraphicsCommandList* cl = inputs.cmdList;
                const UINT read = m_writeIndex ^ 1u;
                ID3D12Resource* historyRead = m_history[read].Get();
                ID3D12Resource* historyWrite = m_history[m_writeIndex].Get();

                // This dispatch's tables in the next ring slot.
                const UINT base = m_ringIndex * DESCRIPTORS_PER_DISPATCH;
                m_ringIndex = (m_ringIndex + 1u) % RING_SLOTS;
                auto cpuAt = [&](UINT index) {
                    D3D12_CPU_DESCRIPTOR_HANDLE h = m_heap->GetCPUDescriptorHandleForHeapStart();
                    h.ptr += static_cast<SIZE_T>(base + index) * m_increment;
                    return h;
                };
                ID3D12Resource* srvs[4] = { inputs.color, inputs.depth, inputs.motionVectors, historyRead };
                for (UINT i = 0; i < 4u; ++i) {
                    D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
                    srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
                    srv.Format = SrvFormat(srvs[i]);
                    srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
                    srv.Texture2D.MipLevels = 1;
                    m_device->CreateShaderResourceView(srvs[i], &srv, cpuAt(i));
                }
                ID3D12Resource* uavs[2] = { inputs.output, historyWrite };
                for (UINT i = 0; i < 2u; ++i) {
                    D3D12_UNORDERED_ACCESS_VIEW_DESC uav{};
                    uav.Format = uavs[i]->GetDesc().Format;
                    uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                    m_device->CreateUnorderedAccessView(uavs[i], nullptr, &uav, cpuAt(4u + i));
                }
                D3D12_GPU_DESCRIPTOR_HANDLE srvTable = m_heap->GetGPUDescriptorHandleForHeapStart();
                srvTable.ptr += static_cast<UINT64>(base) * m_increment;
                D3D12_GPU_DESCRIPTOR_HANDLE uavTable = srvTable;
                uavTable.ptr += static_cast<UINT64>(4u) * m_increment;

                // The inputs arrive in PIXEL_SHADER_RESOURCE (TemporalUpscalerDispatch) and go back to it.
                D3D12_RESOURCE_BARRIER pre[4] = {
                    CD3DX12_RESOURCE_BARRIER::Transition(inputs.color, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, ALL_SHADER_RESOURCE),
                    CD3DX12_RESOURCE_BARRIER::Transition(inputs.depth, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, ALL_SHADER_RESOURCE),
                    CD3DX12_RESOURCE_BARRIER::Transition(inputs.motionVectors, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, ALL_SHADER_RESOURCE),
                    CD3DX12_RESOURCE_BARRIER::Transition(historyRead, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                };
                cl->ResourceBarrier(4u, pre);

                TaaConstants constants{};
                constants.renderSize[0] = static_cast<float>(inputs.renderWidth);
                constants.renderSize[1] = static_cast<float>(inputs.renderHeight);
                constants.outputSize[0] = static_cast<float>(inputs.outputWidth);
                constants.outputSize[1] = static_cast<float>(inputs.outputHeight);
                constants.jitterUv[0] = inputs.jitterPixels[0] / static_cast<float>(inputs.renderWidth);
                constants.jitterUv[1] = inputs.jitterPixels[1] / static_cast<float>(inputs.renderHeight);
                constants.reset = (inputs.reset || !m_historyValid) ? 1.0f : 0.0f;
                constants.currentWeight = CURRENT_WEIGHT;

                ID3D12DescriptorHeap* heaps[] = { m_heap.Get() };
                cl->SetDescriptorHeaps(1u, heaps);
                cl->SetComputeRootSignature(m_rootSignature.Get());
                cl->SetPipelineState(m_pipeline.Get());
                cl->SetComputeRoot32BitConstants(0u, TAA_CONSTANT_COUNT, &constants, 0u);
                cl->SetComputeRootDescriptorTable(1u, srvTable);
                cl->SetComputeRootDescriptorTable(2u, uavTable);
                cl->Dispatch((inputs.outputWidth + 7u) / 8u, (inputs.outputHeight + 7u) / 8u, 1u);

                D3D12_RESOURCE_BARRIER post[4] = {
                    CD3DX12_RESOURCE_BARRIER::Transition(inputs.color, ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
                    CD3DX12_RESOURCE_BARRIER::Transition(inputs.depth, ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
                    CD3DX12_RESOURCE_BARRIER::Transition(inputs.motionVectors, ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE),
                    CD3DX12_RESOURCE_BARRIER::Transition(historyRead, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                };
                // historyWrite stays in UNORDERED_ACCESS; the next dispatch's UAV -> SRV transition orders its read.
                cl->ResourceBarrier(4u, post);

                m_writeIndex = read;
                m_historyValid = true;
                return true;
            }

        private:
            bool CreatePipeline(std::string& error)
            {
                // [0] 8 constants b0, [1] SRV t0-t3, [2] UAV u0-u1, static linear-clamp sampler s0.
                CD3DX12_DESCRIPTOR_RANGE ranges[2];
                ranges[0].Init(D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4u, 0u);
                ranges[1].Init(D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 2u, 0u);
                CD3DX12_ROOT_PARAMETER params[3];
                params[0].InitAsConstants(TAA_CONSTANT_COUNT, 0u);
                params[1].InitAsDescriptorTable(1u, &ranges[0]);
                params[2].InitAsDescriptorTable(1u, &ranges[1]);
                const CD3DX12_STATIC_SAMPLER_DESC sampler(0u, D3D12_FILTER_MIN_MAG_MIP_LINEAR,
                                                          D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                                                          D3D12_TEXTURE_ADDRESS_MODE_CLAMP,
                                                          D3D12_TEXTURE_ADDRESS_MODE_CLAMP);
                const CD3DX12_ROOT_SIGNATURE_DESC rootDesc(3u, params, 1u, &sampler);
                ComPtr<ID3DBlob> blob;
                ComPtr<ID3DBlob> blobError;
                if (FAILED(D3D12SerializeRootSignature(&rootDesc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &blobError)) ||
                    FAILED(m_device->CreateRootSignature(0u, blob->GetBufferPointer(), blob->GetBufferSize(),
                                                         IID_PPV_ARGS(&m_rootSignature)))) {
                    error = "root signature creation";
                    return false;
                }

                const std::wstring target = ShaderCompilationService::ResolveEffectiveComputeShaderTarget(m_device, "6_6");
                std::string profile;
                for (const wchar_t ch : target) {
                    profile.push_back(static_cast<char>(ch));  // "cs_6_6": ASCII only
                }
                std::vector<uint8_t> bytecode;
                if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                        "TaaTemporalUpscaler", L"Effects/PostProcess/TemporalAA_CS.hlsl", "CSMain", profile.c_str(),
                        bytecode)) {
                    error = "TemporalAA_CS.hlsl compile";
                    return false;
                }
                D3D12_COMPUTE_PIPELINE_STATE_DESC psoDesc{};
                psoDesc.pRootSignature = m_rootSignature.Get();
                psoDesc.CS = { bytecode.data(), bytecode.size() };
                if (FAILED(m_device->CreateComputePipelineState(&psoDesc, IID_PPV_ARGS(&m_pipeline)))) {
                    error = "compute pipeline creation";
                    return false;
                }

                D3D12_DESCRIPTOR_HEAP_DESC heapDesc{};
                heapDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
                heapDesc.NumDescriptors = RING_SLOTS * DESCRIPTORS_PER_DISPATCH;
                heapDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
                if (FAILED(m_device->CreateDescriptorHeap(&heapDesc, IID_PPV_ARGS(&m_heap)))) {
                    m_pipeline.Reset();
                    error = "descriptor heap creation";
                    return false;
                }
                m_increment = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                return true;
            }

            ID3D12Device* m_device = nullptr;
            ComPtr<ID3D12RootSignature> m_rootSignature;
            ComPtr<ID3D12PipelineState> m_pipeline;
            ComPtr<ID3D12DescriptorHeap> m_heap;
            UINT m_increment = 0u;
            UINT m_ringIndex = 0u;
            ComPtr<ID3D12Resource> m_history[2];
            UINT m_writeIndex = 0u;
            bool m_historyValid = false;
        };
    }

    std::unique_ptr<ITemporalUpscalerBackend> CreateTaaTemporalUpscalerBackend()
    {
        return std::make_unique<TaaTemporalUpscalerBackend>();
    }
}
