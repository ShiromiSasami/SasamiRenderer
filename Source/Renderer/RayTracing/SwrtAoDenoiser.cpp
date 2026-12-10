#define NOMINMAX
#include "Renderer/RayTracing/SwrtAoDenoiser.h"

#include "Renderer/RayTracing/GpuSoftwareRayTracerResourceUtility.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Utilities/ResourceUploadUtility.h"
import Sasami.Common;
#include "d3dx12.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        using namespace GpuSoftwareRayTracerResourceUtility;

        struct alignas(256) TemporalConstants
        {
            float invVP[16];
            float prevVP[16];
            float cameraPos[3];
            float maxHistory;
            float prevCameraPos[3];
            uint32_t historyValid;
            uint32_t width;
            uint32_t height;
            float depthTolerance;
            float normalThreshold;
        };
        static_assert(sizeof(TemporalConstants) == 256u);

        struct BlurConstants
        {
            uint32_t width;
            uint32_t height;
            int32_t step;
            float planeTolerance;
            uint32_t writeRgba;
        };

        constexpr DXGI_FORMAT kHistoryFormat = DXGI_FORMAT_R16G16_FLOAT;
        constexpr DXGI_FORMAT kSurfaceFormat = DXGI_FORMAT_R16G16B16A16_FLOAT;
        constexpr DXGI_FORMAT kAoFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
        constexpr UINT kBlurConstantCount = sizeof(BlurConstants) / 4u;

        bool CompileCs(ID3D12Device* dev, const wchar_t* path, const char* entry, std::vector<uint8_t>& out)
        {
            const std::wstring target = ShaderCompilationService::ResolveEffectiveComputeShaderTarget(dev, "6_6");
            const std::string profile(target.begin(), target.end());
            return ShaderCompilationService::GetOrCompileShaderBytecodeDxc("SwrtAoDenoiser", path, entry, profile.c_str(), out);
        }
    }

    bool SwrtAoDenoiser::EnsurePipelines(IRHIDevice& device)
    {
        // Failure first: a temporal PSO left over from a run that failed later must not count as ready.
        if (m_pipelinesFailed) return false;
        if (m_temporalPso != nullptr) return true;
        m_pipelinesFailed = true;
        ID3D12Device* dev = device.GetDevice();
        if (dev == nullptr) return false;

        // [0] CBV b0 (temporal), [1] 5 constants b1 (blur), [2] SRV t0-t3, [3] UAV u0-u1.
        // Built through IRhiDevice; the device owns the root signature and PSOs, this class borrows them.
        RhiBindingRangeDesc bindings[4]{};
        bindings[0].type = RhiBindingType::ConstantBuffer;
        bindings[0].inlineRootDescriptor = true;
        bindings[0].bufferResource = true;
        bindings[1].type = RhiBindingType::RootConstants;
        bindings[1].baseRegister = 1;
        bindings[1].rootConstantCount = kBlurConstantCount;
        bindings[2].type = RhiBindingType::ShaderResource;
        bindings[2].descriptorCount = 4;
        bindings[3].type = RhiBindingType::UnorderedAccess;
        bindings[3].descriptorCount = 2;
        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = 4;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        const RhiPipelineLayoutHandle bindableLayout =
            layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
        if (!bindableLayout.IsValid()) {
            DebugLog("SwrtAoDenoiser: CreateRhiPipelineLayout failed.\n");
            return false;
        }
        m_rootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));

        auto makePso = [&](const wchar_t* path, const char* entry, ID3D12PipelineState*& out) {
            std::vector<uint8_t> cs;
            if (!CompileCs(dev, path, entry, cs)) {
                DebugLog("SwrtAoDenoiser: shader compile failed.\n");
                return false;
            }
            RhiComputePipelineDesc desc{};
            desc.layout = layout;
            desc.shader.bytecode = cs.data();
            desc.shader.bytecodeSize = cs.size();
            desc.shader.entryPoint = entry;
            desc.shader.stage = RhiShaderStageFlags::Compute;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
            const RhiPipelineHandle bindable =
                pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
            if (!bindable.IsValid()) {
                DebugLog("SwrtAoDenoiser: CreateRhiComputePipeline failed.\n");
                return false;
            }
            out = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
            return true;
        };
        if (!makePso(L"RayTracing/SWRT/SWRT_AO_Temporal_CS.hlsl", "CS_AoTemporal", m_temporalPso)) return false;
        if (!makePso(L"RayTracing/SWRT/SWRT_AO_Blur_CS.hlsl", "CS_AoBlur", m_blurPso)) return false;

        DescriptorHeapDesc hd{};
        hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        hd.NumDescriptors = kRingSlots * kDispatchesPerFrame * kDescriptorsPerDispatch;
        hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(device.CreateDescriptorHeap(hd, m_heap))) return false;
        m_increment = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        void* mapped = nullptr;
        if (!ResourceUploadUtility::CreateUploadBuffer(device, sizeof(TemporalConstants) * kRingSlots, m_constants, &mapped)) return false;
        m_constantsMapped = static_cast<uint8_t*>(mapped);
        m_pipelinesFailed = false;
        return true;
    }

    bool SwrtAoDenoiser::EnsureTargets(IRHIDevice& device, uint32_t width, uint32_t height)
    {
        if (m_width == width && m_height == height && m_history[0].IsValid()) return true;
        // The old targets may still be referenced by frames in flight.
        device.WaitForGPU();
        m_width = m_height = 0;
        m_historyValid = false;
        constexpr auto kUav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        for (int i = 0; i < 2; ++i) {
            m_history[i].Reset();
            m_surface[i].Reset();
            m_scratch[i].Reset();
            if (!CreateUavTexture2D(device, width, height, kHistoryFormat, kUav, m_history[i]) ||
                !CreateUavTexture2D(device, width, height, kSurfaceFormat, kUav, m_surface[i]) ||
                !CreateUavTexture2D(device, width, height, kHistoryFormat, kUav, m_scratch[i])) {
                return false;
            }
        }
        m_width = width;
        m_height = height;
        return true;
    }

    bool SwrtAoDenoiser::Denoise(IRHIDevice& device, CommandList& cmdList, const FrameInputs& in,
                                 const SwrtAoDenoiseSettings& settings)
    {
        if (!settings.enabled) {
            m_historyValid = false;
            return true;
        }
        if (in.aoTexture == nullptr || in.gbufferNormal == nullptr || in.width == 0 || in.height == 0) return false;
        if (!EnsurePipelines(device) || !EnsureTargets(device, in.width, in.height)) return false;

        ID3D12Device* dev = device.GetDevice();
        ID3D12GraphicsCommandList* cl = cmdList.Get();
        const uint32_t ring = m_ringIndex;
        m_ringIndex = (m_ringIndex + 1u) % kRingSlots;

        // Temporal constants: this frame's VP is the inverse of invVP; the previous frame's VP is
        // what was stored last time.
        float viewProjection[16];
        if (!Math::Invert4x4(in.invViewProjection, viewProjection)) return false;
        TemporalConstants tc{};
        std::memcpy(tc.invVP, in.invViewProjection, sizeof(tc.invVP));
        std::memcpy(tc.prevVP, m_prevViewProjection, sizeof(tc.prevVP));
        std::memcpy(tc.cameraPos, in.cameraPosition, sizeof(tc.cameraPos));
        std::memcpy(tc.prevCameraPos, m_prevCameraPosition, sizeof(tc.prevCameraPos));
        tc.maxHistory = std::max(1.0f, settings.maxHistory);
        tc.historyValid = m_historyValid ? 1u : 0u;
        tc.width = in.width;
        tc.height = in.height;
        tc.depthTolerance = settings.depthTolerance;
        tc.normalThreshold = settings.normalThreshold;
        std::memcpy(m_constantsMapped + ring * sizeof(TemporalConstants), &tc, sizeof(tc));
        std::memcpy(m_prevViewProjection, viewProjection, sizeof(viewProjection));
        std::memcpy(m_prevCameraPosition, in.cameraPosition, sizeof(m_prevCameraPosition));

        const uint32_t write = m_writeIndex;
        const uint32_t read = write ^ 1u;
        m_writeIndex = read;

        const CpuDescriptorHandle cpuStart = m_heap.GetCPUDescriptorHandleForHeapStart();
        const GpuDescriptorHandle gpuStart = m_heap.GetGPUDescriptorHandleForHeapStart();
        uint32_t dispatch = 0;
        // Writes one dispatch's t0-t3 / u0-u1 and returns the GPU handles of its two tables.
        auto writeTables = [&](ID3D12Resource* const srv[4], const DXGI_FORMAT srvFmt[4],
                               ID3D12Resource* const uav[2], const DXGI_FORMAT uavFmt[2],
                               GpuDescriptorHandle& srvTable, GpuDescriptorHandle& uavTable) {
            const UINT base = (ring * kDispatchesPerFrame + dispatch++) * kDescriptorsPerDispatch;
            for (UINT i = 0; i < 4; ++i) {
                CpuDescriptorHandle h = cpuStart;
                h.ptr += static_cast<SIZE_T>(base + i) * m_increment;
                CreateTex2DSrv(dev, srv[i], srvFmt[i], h);
            }
            for (UINT i = 0; i < 2; ++i) {
                CpuDescriptorHandle h = cpuStart;
                h.ptr += static_cast<SIZE_T>(base + 4 + i) * m_increment;
                CreateTex2DUav(dev, uav[i], uavFmt[i], h);
            }
            srvTable = gpuStart;
            srvTable.ptr += static_cast<UINT64>(base) * m_increment;
            uavTable = gpuStart;
            uavTable.ptr += static_cast<UINT64>(base + 4) * m_increment;
        };

        ID3D12DescriptorHeap* heaps[] = { m_heap.Get() };
        cl->SetDescriptorHeaps(1, heaps);
        cl->SetComputeRootSignature(m_rootSignature);
        cl->SetComputeRootConstantBufferView(0, m_constants.GetGPUVirtualAddress() + ring * sizeof(TemporalConstants));
        const UINT gx = (in.width + 15u) / 16u;
        const UINT gy = (in.height + 15u) / 16u;

        // The raw AO is read as an SRV by the temporal pass and written again by the last blur.
        D3D12_RESOURCE_BARRIER pre[3] = {
            MakeTransition(in.aoTexture, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            MakeTransition(m_history[read].Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
            MakeTransition(m_surface[read].Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        };
        cl->ResourceBarrier(3, pre);

        {
            ID3D12Resource* srv[4] = { in.aoTexture, m_history[read].Get(), in.gbufferNormal, m_surface[read].Get() };
            const DXGI_FORMAT srvFmt[4] = { kAoFormat, kHistoryFormat, kSurfaceFormat, kSurfaceFormat };
            ID3D12Resource* uav[2] = { m_history[write].Get(), m_surface[write].Get() };
            const DXGI_FORMAT uavFmt[2] = { kHistoryFormat, kSurfaceFormat };
            GpuDescriptorHandle srvTable{}, uavTable{};
            writeTables(srv, srvFmt, uav, uavFmt, srvTable, uavTable);
            cl->SetPipelineState(m_temporalPso);
            cl->SetComputeRootDescriptorTable(2, srvTable);
            cl->SetComputeRootDescriptorTable(3, uavTable);
            cl->Dispatch(gx, gy, 1);
        }

        D3D12_RESOURCE_BARRIER mid[4] = {
            MakeTransition(in.aoTexture, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
            MakeTransition(m_history[read].Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
            MakeTransition(m_surface[read].Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
            MakeTransition(m_history[write].Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
        };
        cl->ResourceBarrier(4, mid);

        // Blur chain: history[write] -> scratch0 -> scratch1 -> ... ; the last iteration writes the
        // RGBA8 AO texture. With 0 iterations one step-0 pass just copies the history into it.
        // The history itself stays unblurred (SVGF also feeds the temporal pass unfiltered data).
        const uint32_t iterations = std::min(settings.blurIterations, 3u);
        const uint32_t passes = std::max(iterations, 1u);
        ID3D12Resource* source = m_history[write].Get();
        cl->SetPipelineState(m_blurPso);
        for (uint32_t i = 0; i < passes; ++i) {
            const bool last = (i + 1u == passes);
            ID3D12Resource* dest = last ? nullptr : m_scratch[i & 1u].Get();
            ID3D12Resource* srv[4] = { source, in.gbufferNormal, nullptr, nullptr };
            const DXGI_FORMAT srvFmt[4] = { kHistoryFormat, kSurfaceFormat, kHistoryFormat, kHistoryFormat };
            ID3D12Resource* uav[2] = { dest, last ? in.aoTexture : nullptr };
            const DXGI_FORMAT uavFmt[2] = { kHistoryFormat, kAoFormat };
            GpuDescriptorHandle srvTable{}, uavTable{};
            writeTables(srv, srvFmt, uav, uavFmt, srvTable, uavTable);
            BlurConstants bc{ in.width, in.height, iterations == 0 ? 0 : static_cast<int32_t>(1u << i),
                              settings.planeTolerance, last ? (settings.showHistoryLength ? 2u : 1u) : 0u };
            cl->SetComputeRoot32BitConstants(1, kBlurConstantCount, &bc, 0);
            cl->SetComputeRootDescriptorTable(2, srvTable);
            cl->SetComputeRootDescriptorTable(3, uavTable);
            cl->Dispatch(gx, gy, 1);
            if (!last) {
                D3D12_RESOURCE_BARRIER b = MakeTransition(dest, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
                cl->ResourceBarrier(1, &b);
                if (source != m_history[write].Get()) {
                    D3D12_RESOURCE_BARRIER back = MakeTransition(source, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                    cl->ResourceBarrier(1, &back);
                }
                source = dest;
            }
        }

        // Everything owned here rests in UNORDERED_ACCESS between frames.
        std::vector<D3D12_RESOURCE_BARRIER> post;
        post.push_back(MakeTransition(m_history[write].Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
        if (source != m_history[write].Get()) {
            post.push_back(MakeTransition(source, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
        }
        cl->ResourceBarrier(static_cast<UINT>(post.size()), post.data());
        m_historyValid = true;
        return true;
    }
}
