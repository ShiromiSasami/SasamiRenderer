// GpuSoftwareRayTracerReSTIR.cpp
// ReSTIR reflection and shadow rendering passes.
#define NOMINMAX
#include "Renderer/RayTracing/GpuSoftwareRayTracer.h"

#include "Renderer/RayTracing/GpuSoftwareRayTracerResourceUtility.h"
#include "Renderer/Scene/RenderLightProxy.h"
#include "Renderer/Scene/LightSystem.h"
#include "Renderer/Utilities/ResourceUploadUtility.h"

import Sasami.Common;

// NRD/NRI declarations (NRDIntegration.hpp included only in GpuSoftwareRayTracer.cpp)
#include "NRI.h"
#include "NRIDeviceCreation.h"
#include "Extensions/NRIWrapperD3D12.h"
#include "Extensions/NRIHelper.h"
#include "NRD.h"
#include "NRDIntegration.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <vector>

#include <d3dcompiler.h>
#include <dxcapi.h>
#include <wrl.h>

#include "d3dx12.h"


using Microsoft::WRL::ComPtr;


namespace SasamiEngine::inline Renderer
{
    namespace
    {
        using namespace GpuSoftwareRayTracerResourceUtility;

    } // anonymous namespace


    void GpuSoftwareRayTracer::UploadReSTIRLights(const ReflectionTextureDesc& desc,
                                                  uint32_t& outPointCount, uint32_t& outSpotCount)
    {
        uint32_t nPt = 0, nSp = 0;
        if (desc.frameDesc.pointLights)
        {
            nPt = std::min((uint32_t)desc.frameDesc.pointLights->size(), kMaxPointLights);
            auto* dst = reinterpret_cast<GpuPointLightRT*>(m_lightDataMapped);
            for (uint32_t i = 0; i < nPt; ++i)
            {
                const auto& src = (*desc.frameDesc.pointLights)[i];
                dst[i].pos[0] = src.pos[0];
                dst[i].pos[1] = src.pos[1];
                dst[i].pos[2] = src.pos[2];
                dst[i].range  = src.range;
                dst[i].colorIntensity[0] = src.color[0] * src.intensity;
                dst[i].colorIntensity[1] = src.color[1] * src.intensity;
                dst[i].colorIntensity[2] = src.color[2] * src.intensity;
                dst[i].pad = 0.0f;
            }
        }
        if (desc.frameDesc.spotLights)
        {
            nSp = std::min((uint32_t)desc.frameDesc.spotLights->size(), kMaxSpotLights);
            uint8_t* spotBase = m_lightDataMapped
                + kMaxPointLights * sizeof(GpuPointLightRT);
            auto* dst = reinterpret_cast<GpuSpotLightRT*>(spotBase);
            for (uint32_t i = 0; i < nSp; ++i)
            {
                const auto& src = (*desc.frameDesc.spotLights)[i];
                dst[i].pos[0] = src.pos[0];
                dst[i].pos[1] = src.pos[1];
                dst[i].pos[2] = src.pos[2];
                dst[i].range  = src.range;
                float dir[3]{};
                Math::DirectionFromYawPitch(src.yaw, src.pitch, dir);
                dst[i].dir[0] = dir[0];
                dst[i].dir[1] = dir[1];
                dst[i].dir[2] = dir[2];
                dst[i].cosInner       = std::cos(src.innerAngle);
                dst[i].colorIntensity[0] = src.color[0] * src.intensity;
                dst[i].colorIntensity[1] = src.color[1] * src.intensity;
                dst[i].colorIntensity[2] = src.color[2] * src.intensity;
                dst[i].cosOuter       = std::cos(src.outerAngle);
            }
        }
        outPointCount = nPt;
        outSpotCount  = nSp;
    }


    bool GpuSoftwareRayTracer::RenderReflectionTextureReSTIR(
                                                        const ReflectionTextureDesc& desc,
                                                        IRHIDevice& device,
                                                        CommandList& cmdList,
                                                        Resource& outTexture,
                                                        RayTracingRuntimeStats& outStats)
    {
        (void)outStats;
        if (!m_restirPipelineReady || !outTexture.IsValid()) return false;
        if (desc.width == 0 || desc.height == 0) return false;

        ID3D12Device*              dev = device.GetDevice();
        ID3D12GraphicsCommandList* cl  = cmdList.Get();
        if (!dev || !cl) return false;

        // ---- Reallocate internal buffers if resolution changed ----
        if (desc.width != m_restirWidth || desc.height != m_restirHeight)
        {
            if (!AllocateReSTIRBuffers(device, desc.width, desc.height)) return false;
        }

        // ---- NRD denoiser integration (render.swrtnrd, off by default) ----
        // While off or after a failed RecreateD3D12 the raw shaded result is used below.
        if (m_nrdEnabled && !m_nrdReady && !m_nrdInitFailed && m_restirWidth > 0 && m_restirHeight > 0)
        {
            InitializeNrdIntegration(device, m_restirWidth, m_restirHeight);
        }
        const bool runNrd = IsNrdActive();

        // ---- Upload light data (persistently-mapped upload buffer) ----
        uint32_t nPt = 0, nSp = 0;
        UploadReSTIRLights(desc, nPt, nSp);

        // ---- Fill constant buffer slots ----
        {
            ReSTIRFrameConstants base{};
            FillReSTIRConstants(desc, 1.0f, base);
            base.pointLightCount = nPt;
            base.spotLightCount  = nSp;
            memcpy(m_restirConstantsMapped, &base, sizeof(base));

            static const float kSteps[5] = { 1.f, 2.f, 4.f, 8.f, 16.f };
            for (int i = 0; i < 5; ++i)
            {
                ReSTIRFrameConstants ac{};
                FillReSTIRConstants(desc, kSteps[i], ac);
                ac.pointLightCount = nPt;
                ac.spotLightCount  = nSp;
                memcpy(m_restirConstantsMapped + (UINT64)(i + 1) * kReSTIRCbufSlotSize, &ac, sizeof(ac));
            }
            // Slot 6 belongs to RenderShadowReSTIR, which fills it itself.
        }

        // ---- Common heap / root state ----
        const UINT gx = (desc.width  + 15u) / 16u;
        const UINT gy = (desc.height + 15u) / 16u;

        ID3D12DescriptorHeap* heaps[] = { m_descHeap.Get() };
        cl->SetDescriptorHeaps(1, heaps);
        cl->SetComputeRootSignature(m_restirRootSignature);

        const D3D12_GPU_DESCRIPTOR_HANDLE heapGpuStart =
            m_descHeap.GetGPUDescriptorHandleForHeapStart();

        D3D12_GPU_DESCRIPTOR_HANDLE bvhGpu = heapGpuStart;           // slots 0-5

        const D3D12_GPU_VIRTUAL_ADDRESS cbBase =
            m_restirConstantsBuffer.GetGPUVirtualAddress();
        const D3D12_GPU_VIRTUAL_ADDRESS ptLightsVA =
            m_lightDataBuffer.GetGPUVirtualAddress();
        const D3D12_GPU_VIRTUAL_ADDRESS spLightsVA =
            ptLightsVA + kMaxPointLights * sizeof(GpuPointLightRT);

        constexpr auto kSrv     = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        constexpr auto kUav     = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
        constexpr auto kCopySrc = D3D12_RESOURCE_STATE_COPY_SOURCE;
        constexpr auto kCopyDst = D3D12_RESOURCE_STATE_COPY_DEST;
        constexpr D3D12_GPU_VIRTUAL_ADDRESS kNullVA = 0ull;

        // Per-pass descriptor slot helpers.
        // Slots are double-buffered by frame index so CPU can write frame N's descriptors
        // while the GPU is still executing frame N-1's dispatches, with no race condition
        // and no WaitForGPU required.
        // Frame slot layout: frameSlot s, pass p starts at kReSTIRPassDescBase
        // + s * passCount * stride + p * stride; SRV[0..3], UAV[4..6].
        const UINT frameSlot = m_restirFrameIndex & 1u;
        const UINT frameSlotOffset = frameSlot * kReSTIRPassCount * kReSTIRPassDescStride;
        auto PassSrvBase = [&](int p) -> UINT {
            return kReSTIRPassDescBase + frameSlotOffset + static_cast<UINT>(p) * kReSTIRPassDescStride;
        };
        auto PassUavBase = [&](int p) -> UINT {
            return PassSrvBase(p) + 4u;
        };
        auto PassSrvGpu = [&](int p) -> D3D12_GPU_DESCRIPTOR_HANDLE {
            D3D12_GPU_DESCRIPTOR_HANDLE h = heapGpuStart;
            h.ptr += PassSrvBase(p) * m_descIncrementSize;
            return h;
        };
        auto PassUavGpu = [&](int p) -> D3D12_GPU_DESCRIPTOR_HANDLE {
            D3D12_GPU_DESCRIPTOR_HANDLE h = heapGpuStart;
            h.ptr += PassUavBase(p) * m_descIncrementSize;
            return h;
        };
        auto WritePassSRV = [&](int p, UINT s, Resource& tex, DXGI_FORMAT fmt) {
            D3D12_CPU_DESCRIPTOR_HANDLE h = m_descHeap.GetCPUDescriptorHandleForHeapStart();
            h.ptr += (PassSrvBase(p) + s) * m_descIncrementSize;
            CreateTex2DSrv(dev, tex.Get(), fmt, h);
        };
        auto WritePassSRVRaw = [&](int p, UINT s, ID3D12Resource* tex, DXGI_FORMAT fmt) {
            D3D12_CPU_DESCRIPTOR_HANDLE h = m_descHeap.GetCPUDescriptorHandleForHeapStart();
            h.ptr += (PassSrvBase(p) + s) * m_descIncrementSize;
            CreateTex2DSrv(dev, tex, fmt, h);
        };
        auto WritePassUAV = [&](int p, UINT s, Resource& tex, DXGI_FORMAT fmt) {
            D3D12_CPU_DESCRIPTOR_HANDLE h = m_descHeap.GetCPUDescriptorHandleForHeapStart();
            h.ptr += (PassUavBase(p) + s) * m_descIncrementSize;
            CreateTex2DUav(dev, tex.Get(), fmt, h);
        };

        // ---- Pre-write ALL per-pass descriptors before recording any dispatches ----
        // SetComputeRootDescriptorTable records a GPU heap pointer; the GPU reads the
        // actual descriptor at ExecuteCommandLists time. If multiple passes share the
        // same heap slots and the CPU overwrites them between SetDescriptorTable calls,
        // every pass sees the last-written value. Assigning unique slots per pass and
        // writing them all up front makes each pass reference stable, independent data.

        // Pass 0 (Initial): SRV[0..2]=raster GBuffer, UAV[0]=secondary GBuffer,
        // UAV[1]=secondary hit position, UAV[2]=secondary hit material.
        if (desc.gbufferNormalTex)
            WritePassSRVRaw(0, 0u, desc.gbufferNormalTex, DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (desc.gbufferMaterialTex)
            WritePassSRVRaw(0, 1u, desc.gbufferMaterialTex, DXGI_FORMAT_R8G8B8A8_UNORM);
        // GBuffer PS writes linear albedo; the _SRGB view encodes on write and decodes on read
        // so the 8-bit store keeps its precision in the darks.
        if (desc.gbufferAlbedoTex)
            WritePassSRVRaw(0, 2u, desc.gbufferAlbedoTex, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        WritePassUAV(0, 0u, m_gBufferTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassUAV(0, 1u, m_hitPositionTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassUAV(0, 2u, m_hitMaterialTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        // Pass 1 (Temporal): SRV[0]=gBuffer, SRV[1]=prevGBuffer, SRV[3]=hitPosition
        WritePassSRV(1, 0u, m_gBufferTexture,     DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassSRV(1, 1u, m_prevGBufferTexture,  DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassSRV(1, 3u, m_hitPositionTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        // Pass 2 (Spatial): SRV[0]=gBuffer, SRV[1]=hitMaterial, SRV[2]=hitPosition
        WritePassSRV(2, 0u, m_gBufferTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassSRV(2, 1u, m_hitMaterialTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassSRV(2, 2u, m_hitPositionTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        // Pass 3 (Shade): SRV[0]=gBuffer, SRV[1]=hitMaterial, SRV[3]=hitPosition; UAV[0]=shadedColor
        WritePassSRV(3, 0u, m_gBufferTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassSRV(3, 1u, m_hitMaterialTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassSRV(3, 3u, m_hitPositionTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassUAV(3, 0u, m_shadedColorTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        // Pass 4 (Shade temporal accumulate into prevColor): SRV[0]=shadedColor, SRV[1]=prevColor
        WritePassSRV(4, 0u, m_shadedColorTexture, DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassSRV(4, 1u, m_prevColorTexture,   DXGI_FORMAT_R16G16B16A16_FLOAT);
        // Pass 5 (NRD Pack): SRV[0]=shadedColor, SRV[1]=secondary gBuffer, SRV[2]=raster material,
        //                     SRV[3]=raster normal; UAV[0]=nrdDiffIn, UAV[1]=nrdViewZ, UAV[2]=nrdNormalRoughness
        WritePassSRV(5, 0u, m_shadedColorTexture,  DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassSRV(5, 1u, m_gBufferTexture,       DXGI_FORMAT_R16G16B16A16_FLOAT);
        if (desc.gbufferMaterialTex)
            WritePassSRVRaw(5, 2u, desc.gbufferMaterialTex, DXGI_FORMAT_R8G8B8A8_UNORM);
        if (desc.gbufferNormalTex)
            WritePassSRVRaw(5, 3u, desc.gbufferNormalTex, DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassUAV(5, 0u, m_nrdDiffIn,           DXGI_FORMAT_R16G16B16A16_FLOAT);
        WritePassUAV(5, 1u, m_nrdViewZ,             DXGI_FORMAT_R16_FLOAT);
        WritePassUAV(5, 2u, m_nrdNormalRoughness,   DXGI_FORMAT_R10G10B10A2_UNORM);
        // Pass 6 (A-Trous ping→pong): SRV[0]=nrdDiffOut, SRV[1]=gBuffer; UAV[0]=atrousPingPong
        if (m_atrousReady)
        {
            WritePassSRV(6, 0u, m_nrdDiffOut,      DXGI_FORMAT_R16G16B16A16_FLOAT);
            WritePassSRV(6, 1u, m_gBufferTexture,   DXGI_FORMAT_R16G16B16A16_FLOAT);
            WritePassUAV(6, 0u, m_atrousPingPong,   DXGI_FORMAT_R16G16B16A16_FLOAT);
            // Pass 7 (A-Trous pong→ping): SRV[0]=atrousPingPong, SRV[1]=gBuffer; UAV[0]=nrdDiffOut
            WritePassSRV(7, 0u, m_atrousPingPong,   DXGI_FORMAT_R16G16B16A16_FLOAT);
            WritePassSRV(7, 1u, m_gBufferTexture,   DXGI_FORMAT_R16G16B16A16_FLOAT);
            WritePassUAV(7, 0u, m_nrdDiffOut,       DXGI_FORMAT_R16G16B16A16_FLOAT);
        }

        // Helper: bind all 9 root parameters with per-pass descriptor tables
        auto BindRoots = [&](D3D12_GPU_VIRTUAL_ADDRESS cbVA,
                             D3D12_GPU_VIRTUAL_ADDRESS lightPtVA,
                             D3D12_GPU_VIRTUAL_ADDRESS lightSpVA,
                             D3D12_GPU_VIRTUAL_ADDRESS reservoirInVA,
                             D3D12_GPU_VIRTUAL_ADDRESS reservoirOutVA,
                             D3D12_GPU_DESCRIPTOR_HANDLE passSrvGpuH,
                             D3D12_GPU_DESCRIPTOR_HANDLE passUavGpuH,
                             D3D12_GPU_VIRTUAL_ADDRESS prevTemporalVA)
        {
            cl->SetComputeRootConstantBufferView (0, cbVA);
            cl->SetComputeRootDescriptorTable    (1, bvhGpu);
            cl->SetComputeRootDescriptorTable    (2, passSrvGpuH);
            cl->SetComputeRootDescriptorTable    (3, passUavGpuH);
            cl->SetComputeRootShaderResourceView (4, lightPtVA);
            cl->SetComputeRootShaderResourceView (5, lightSpVA);
            cl->SetComputeRootShaderResourceView (6, reservoirInVA);
            cl->SetComputeRootUnorderedAccessView(7, reservoirOutVA);
            cl->SetComputeRootShaderResourceView (8, prevTemporalVA);
        };

        // =========================================================================
        // Pass 1: GBuffer capture + Initial Reservoir (WRS M=8)
        // u0 = gBuffer (scratch UAV[0]),  u3 = reservoirBuffer[0] (inline UAV)
        // t12/t13 = lights,  BVH t0-t5 used for primary rays
        // =========================================================================
        {
            D3D12_RESOURCE_BARRIER pre[] = {
                MakeTransition(m_gBufferTexture.Get(),     kSrv, kUav),
                MakeTransition(m_hitPositionTexture.Get(), kSrv, kUav),
                MakeTransition(m_hitMaterialTexture.Get(), kSrv, kUav),
                MakeTransition(m_reservoirBuffer[0].Get(), kSrv, kUav),
            };
            cl->ResourceBarrier(4, pre);

            cl->SetPipelineState(m_restirInitialPso);
            BindRoots(cbBase, ptLightsVA, spLightsVA,
                      kNullVA, m_reservoirBuffer[0].GetGPUVirtualAddress(),
                      PassSrvGpu(0), PassUavGpu(0), kNullVA);
#if defined(_DEBUG)
            DebugIncrementDispatchCount();
            {
                char buf[256];
                snprintf(buf, sizeof(buf),
                    "[DispatchDiag] idx=%u pass=ReSTIR_Initial lightBufValid=%d lightVA=0x%llX\n",
                    DebugGetDispatchCount(), m_lightDataBuffer.IsValid() ? 1 : 0,
                    (unsigned long long)ptLightsVA);
                DebugLog(buf);
            }
#endif
            cl->Dispatch(gx, gy, 1u);

            D3D12_RESOURCE_BARRIER post[] = {
                MakeTransition(m_gBufferTexture.Get(),     kUav, kSrv),
                MakeTransition(m_hitPositionTexture.Get(), kUav, kSrv),
                MakeTransition(m_hitMaterialTexture.Get(), kUav, kSrv),
                MakeTransition(m_reservoirBuffer[0].Get(), kUav, kSrv),
            };
            cl->ResourceBarrier(4, post);
        }

        // =========================================================================
        // Pass 2: Temporal Reservoir Reuse  (ping-pong fix)
        // t6  = gBuffer (scratch SRV[0]),  t7 = prevGBuffer (scratch SRV[1])
        // t14 = reservoirBuffer[0] (current-frame initial, inline SRV)
        // t15 = reservoirBuffer[prevTemporalIdx] (prev-frame temporal output, inline SRV)
        // u3  = reservoirBuffer[temporalWriteIdx] (temporal output, inline UAV)
        //
        // Ping-pong:  even frame → write [2], prev = [1]
        //             odd  frame → write [1], prev = [2]
        // =========================================================================
        {
            const uint32_t temporalWriteIdx = (m_restirFrameIndex % 2u == 0u) ? 2u : 1u;
            const uint32_t prevTemporalIdx  = (m_restirFrameIndex % 2u == 0u) ? 1u : 2u;

            D3D12_RESOURCE_BARRIER pre[] = {
                MakeTransition(m_reservoirBuffer[temporalWriteIdx].Get(), kSrv, kUav),
            };
            cl->ResourceBarrier(1, pre);

            cl->SetPipelineState(m_restirTemporalPso);
            BindRoots(cbBase, ptLightsVA, spLightsVA,
                      m_reservoirBuffer[0].GetGPUVirtualAddress(),
                      m_reservoirBuffer[temporalWriteIdx].GetGPUVirtualAddress(),
                      PassSrvGpu(1), PassUavGpu(1),
                      m_reservoirBuffer[prevTemporalIdx].GetGPUVirtualAddress());
#if defined(_DEBUG)
            DebugIncrementDispatchCount();
#endif
            cl->Dispatch(gx, gy, 1u);

            D3D12_RESOURCE_BARRIER post[] = {
                MakeTransition(m_reservoirBuffer[temporalWriteIdx].Get(), kUav, kSrv),
            };
            cl->ResourceBarrier(1, post);

        // =========================================================================
        // Pass 3: Spatial Reservoir Reuse
        // t6  = gBuffer (scratch SRV[0])
        // t14 = reservoirBuffer[temporalWriteIdx] (temporal output, inline SRV)
        // u3  = reservoirBuffer[0] (spatial output -> shade input, inline UAV)
        // =========================================================================
            D3D12_RESOURCE_BARRIER pre3[] = {
                MakeTransition(m_reservoirBuffer[0].Get(), kSrv, kUav),
            };
            cl->ResourceBarrier(1, pre3);

            cl->SetPipelineState(m_restirSpatialPso);
            BindRoots(cbBase, ptLightsVA, spLightsVA,
                      m_reservoirBuffer[temporalWriteIdx].GetGPUVirtualAddress(),
                      m_reservoirBuffer[0].GetGPUVirtualAddress(),
                      PassSrvGpu(2), PassUavGpu(2), kNullVA);
#if defined(_DEBUG)
            DebugIncrementDispatchCount();
#endif
            cl->Dispatch(gx, gy, 1u);

            D3D12_RESOURCE_BARRIER post3[] = {
                MakeTransition(m_reservoirBuffer[0].Get(), kUav, kSrv),
            };
            cl->ResourceBarrier(1, post3);
        }

        // =========================================================================
        // Pass 4: Final Shading (shadow ray + PBR)
        // t6 = gBuffer (scratch SRV[0]),  u0 = shadedColor (scratch UAV[0])
        // t12/t13 = lights,  t14 = reservoirBuffer[0] (inline SRV)
        // =========================================================================
        {
            D3D12_RESOURCE_BARRIER pre[] = {
                MakeTransition(m_shadedColorTexture.Get(), kSrv, kUav),
            };
            cl->ResourceBarrier(1, pre);

            cl->SetPipelineState(m_restirShadePso);
            BindRoots(cbBase, ptLightsVA, spLightsVA,
                      m_reservoirBuffer[0].GetGPUVirtualAddress(),
                      kNullVA,
                      PassSrvGpu(3), PassUavGpu(3), kNullVA);
#if defined(_DEBUG)
            DebugIncrementDispatchCount();
            {
                char buf[256];
                snprintf(buf, sizeof(buf),
                    "[DispatchDiag] idx=%u pass=ReSTIR_Shade lightBufValid=%d lightVA=0x%llX\n",
                    DebugGetDispatchCount(), m_lightDataBuffer.IsValid() ? 1 : 0,
                    (unsigned long long)ptLightsVA);
                DebugLog(buf);
            }
#endif
            cl->Dispatch(gx, gy, 1u);

            D3D12_RESOURCE_BARRIER post[] = {
                MakeTransition(m_shadedColorTexture.Get(), kUav, kSrv),
            };
            cl->ResourceBarrier(1, post);
        }

        // =========================================================================
        // Pass 5: NRD Pack – convert shaded color + GBuffer into NRD input textures
        // t6 = shadedColor  t7 = gBuffer  t8 = material
        // u0 = nrdDiffIn   u1 = nrdViewZ  u2 = nrdNormalRoughness
        // =========================================================================
        {
            D3D12_RESOURCE_BARRIER pre[] = {
                MakeTransition(m_nrdDiffIn.Get(),          kSrv, kUav),
                MakeTransition(m_nrdViewZ.Get(),            kSrv, kUav),
                MakeTransition(m_nrdNormalRoughness.Get(),  kSrv, kUav),
            };
            cl->ResourceBarrier(3, pre);

            cl->SetPipelineState(m_nrdPackPso);
            BindRoots(cbBase, kNullVA, kNullVA, kNullVA, kNullVA,
                      PassSrvGpu(5), PassUavGpu(5), kNullVA);
#if defined(_DEBUG)
            DebugIncrementDispatchCount();
#endif
            cl->Dispatch(gx, gy, 1u);

            D3D12_RESOURCE_BARRIER post[] = {
                MakeTransition(m_nrdDiffIn.Get(),          kUav, kSrv),
                MakeTransition(m_nrdViewZ.Get(),            kUav, kSrv),
                MakeTransition(m_nrdNormalRoughness.Get(),  kUav, kSrv),
            };
            cl->ResourceBarrier(3, post);
        }

        // =========================================================================
        // NRD RELAX_DIFFUSE denoise
        // =========================================================================
        if (runNrd)
        {
            m_nrdIntegration->NewFrame();

            nrd::CommonSettings commonSettings = {};
            // Provide identity matrices – proper view/projection matrices improve quality
            // but NRD works without them (temporal accumulation is degraded only).
            commonSettings.frameIndex = m_nrdFrameIndex++;
            commonSettings.resourceSize[0]     = static_cast<uint16_t>(desc.width);
            commonSettings.resourceSize[1]     = static_cast<uint16_t>(desc.height);
            commonSettings.resourceSizePrev[0] = static_cast<uint16_t>(desc.width);
            commonSettings.resourceSizePrev[1] = static_cast<uint16_t>(desc.height);
            commonSettings.rectSize[0]     = static_cast<uint16_t>(desc.width);
            commonSettings.rectSize[1]     = static_cast<uint16_t>(desc.height);
            commonSettings.rectSizePrev[0] = static_cast<uint16_t>(desc.width);
            commonSettings.rectSizePrev[1] = static_cast<uint16_t>(desc.height);
            commonSettings.motionVectorScale[0] = 1.0f;
            commonSettings.motionVectorScale[1] = 1.0f;
            commonSettings.motionVectorScale[2] = 0.0f; // 2D screen-space MV
            if (desc.cameraChanged || m_nrdRestart)
                commonSettings.accumulationMode = nrd::AccumulationMode::RESTART;
            m_nrdRestart = false;

            m_nrdIntegration->SetCommonSettings(commonSettings);

            nrd::RelaxSettings relaxSettings = {};
            m_nrdIntegration->SetDenoiserSettings(0u, &relaxSettings);

            // Transition nrdDiffOut to UAV so NRD can write to it
            {
                D3D12_RESOURCE_BARRIER b = MakeTransition(m_nrdDiffOut.Get(), kSrv, kUav);
                cl->ResourceBarrier(1, &b);
            }

            nrd::ResourceSnapshot resourceSnapshot;
            resourceSnapshot.restoreInitialState = false;

            auto MakeNrdResource = [](ID3D12Resource* res, DXGI_FORMAT fmt,
                                      nri::AccessBits access, nri::Layout layout,
                                      nri::StageBits stages) -> nrd::Resource
            {
                nrd::Resource r{};
                r.d3d12.resource = res;
                r.d3d12.format   = static_cast<DXGIFormat>(fmt);
                r.state.access   = access;
                r.state.layout   = layout;
                r.state.stages   = stages;
                return r;
            };

            constexpr auto kSrvAccess  = nri::AccessBits::SHADER_RESOURCE;
            constexpr auto kUavAccess  = nri::AccessBits::SHADER_RESOURCE_STORAGE;
            constexpr auto kSrvLayout  = nri::Layout::SHADER_RESOURCE;
            constexpr auto kUavLayout  = nri::Layout::SHADER_RESOURCE_STORAGE;
            constexpr auto kCompStage  = nri::StageBits::COMPUTE_SHADER;

            nrd::Resource resDiffIn = MakeNrdResource(
                m_nrdDiffIn.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT,
                kSrvAccess, kSrvLayout, kCompStage);
            nrd::Resource resViewZ = MakeNrdResource(
                m_nrdViewZ.Get(), DXGI_FORMAT_R16_FLOAT,
                kSrvAccess, kSrvLayout, kCompStage);
            nrd::Resource resNormRough = MakeNrdResource(
                m_nrdNormalRoughness.Get(), DXGI_FORMAT_R10G10B10A2_UNORM,
                kSrvAccess, kSrvLayout, kCompStage);
            nrd::Resource resMV = MakeNrdResource(
                m_nrdMotionVec.Get(), DXGI_FORMAT_R16G16_FLOAT,
                kSrvAccess, kSrvLayout, kCompStage);
            nrd::Resource resDiffOut = MakeNrdResource(
                m_nrdDiffOut.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT,
                kUavAccess, kUavLayout, kCompStage);

            resourceSnapshot.SetResource(nrd::ResourceType::IN_SPEC_RADIANCE_HITDIST, resDiffIn);
            resourceSnapshot.SetResource(nrd::ResourceType::IN_VIEWZ,                 resViewZ);
            resourceSnapshot.SetResource(nrd::ResourceType::IN_NORMAL_ROUGHNESS,      resNormRough);
            resourceSnapshot.SetResource(nrd::ResourceType::IN_MV,                    resMV);
            resourceSnapshot.SetResource(nrd::ResourceType::OUT_SPEC_RADIANCE_HITDIST, resDiffOut);

            nri::CommandBufferD3D12Desc cmdBufDesc = {};
            cmdBufDesc.d3d12CommandList      = cl;
            cmdBufDesc.d3d12CommandAllocator = nullptr; // optional

            const nrd::Identifier denoiser0 = 0u;
            m_nrdIntegration->DenoiseD3D12(&denoiser0, 1u, cmdBufDesc, resourceSnapshot);

            // Re-bind our descriptor heap (NRD replaces it during Denoise)
            ID3D12DescriptorHeap* ownHeap = m_descHeap.Get();
            cl->SetDescriptorHeaps(1, &ownHeap);
            cl->SetComputeRootSignature(m_restirRootSignature);

            // Transition nrdDiffOut back to SRV for the copy below
            {
                D3D12_RESOURCE_BARRIER b = MakeTransition(m_nrdDiffOut.Get(), kUav, kSrv);
                cl->ResourceBarrier(1, &b);
            }
        }
        else
        {
            // NRD not ready: fall back to copying shadedColor directly
        }

        // =========================================================================
        // A-Trous spatial denoising (3 passes: step=1,2,4) on NRD output
        // Pass 6: nrdDiffOut(SRV) → atrousPingPong(UAV)
        // Pass 7: atrousPingPong(SRV) → nrdDiffOut(UAV)
        // Pass 6: nrdDiffOut(SRV) → atrousPingPong(UAV)  ← final result in atrousPingPong
        // =========================================================================
        const bool runATrous = m_atrousReady && m_restirATrousPso && m_nrdReady && !m_nrdIntegration;
        if (runATrous)
        {
            // nrdDiffOut is already in SRV state after NRD. Run 5 A-Trous passes (step=1,2,4,8,16)
            // ping-ponging between nrdDiffOut and atrousPingPong (SVGF: Schied et al. 2017).
            // Final result lands in atrousPingPong (5 passes = odd, ping path last).
            {
                for (int ai = 0; ai < 5; ++ai)
                {
                    const bool pingPass = (ai % 2 == 0); // true = Pass6 (nrdDiffOut→pong), false = Pass7 (pong→nrdDiffOut)
                    const D3D12_GPU_VIRTUAL_ADDRESS cbATrous = cbBase + (UINT64)(ai + 1) * kReSTIRCbufSlotSize;
                    ID3D12Resource* readTex  = pingPass ? m_nrdDiffOut.Get()     : m_atrousPingPong.Get();
                    ID3D12Resource* writeTex = pingPass ? m_atrousPingPong.Get() : m_nrdDiffOut.Get();
                    int passIdx = pingPass ? 6 : 7;

                    D3D12_RESOURCE_BARRIER pre = MakeTransition(writeTex, kSrv, kUav);
                    cl->ResourceBarrier(1, &pre);
                    (void)readTex; // SRV state maintained from previous barrier

                    cl->SetPipelineState(m_restirATrousPso);
                    BindRoots(cbATrous, kNullVA, kNullVA, kNullVA, kNullVA,
                              PassSrvGpu(passIdx), PassUavGpu(passIdx), kNullVA);
#if defined(_DEBUG)
                    DebugIncrementDispatchCount();
#endif
                    cl->Dispatch(gx, gy, 1u);

                    D3D12_RESOURCE_BARRIER post = MakeTransition(writeTex, kUav, kSrv);
                    cl->ResourceBarrier(1, &post);
                }
                // After 5 passes: final result is in atrousPingPong (SRV state).
            }
        }

        // After A-Trous: use atrousPingPong if available, else nrdDiffOut or shadedColor
        ID3D12Resource* srcTex;
        if (runATrous)
            srcTex = m_atrousPingPong.Get();
        else if (runNrd)
            srcTex = m_nrdDiffOut.Get();
        else
            srcTex = m_shadedColorTexture.Get();

        // =========================================================================
        // Colour temporal accumulation (CS_ReflectionTemporal, shared with Legacy)
        // NRD and the A-Trous pass above are both off, so without this the output is
        // the raw one-sample shade of this frame: the GGX lobe sample and the reservoir
        // pick change every frame, and with the camera moving the reservoir history is
        // mostly rejected, so glossy reflections flickered. The history is reprojected
        // through the primary surface (raster GBuffer distance + previous VP) and dropped
        // on depth / normal / material mismatch (SVGF-style, Schied et al. 2017).
        // =========================================================================
        bool colorTemporalRan = false;
        if (desc.denoiserEnabled && desc.restirColorTemporal && m_reflTemporalPso &&
            desc.gbufferNormalTex && desc.gbufferMaterialTex)
        {
            bool firstFrame = false;
            EnsureReflectionHistory(device, desc.width, desc.height, true, firstFrame);
            if (m_reflHistoryA.IsValid() && m_reflHistoryB.IsValid() &&
                m_reflHistoryMetaA.IsValid() && m_reflHistoryMetaB.IsValid() &&
                m_reflHistoryMaterialA.IsValid() && m_reflHistoryMaterialB.IsValid())
            {
                Resource& histRead      = m_reflHistoryPingA ? m_reflHistoryB : m_reflHistoryA;
                Resource& histWrite     = m_reflHistoryPingA ? m_reflHistoryA : m_reflHistoryB;
                Resource& metaRead      = m_reflHistoryPingA ? m_reflHistoryMetaB : m_reflHistoryMetaA;
                Resource& metaWrite     = m_reflHistoryPingA ? m_reflHistoryMetaA : m_reflHistoryMetaB;
                Resource& materialRead  = m_reflHistoryPingA ? m_reflHistoryMaterialB : m_reflHistoryMaterialA;
                Resource& materialWrite = m_reflHistoryPingA ? m_reflHistoryMaterialA : m_reflHistoryMaterialB;

                // Own descriptor passes (8 = t0-t5, 9 = u0-u2) in this frame's slot, so
                // nothing recorded earlier in this command list sees them change.
                const int srvPass = kReSTIRColorTemporalSrvPass;
                const int uavPass = kReSTIRColorTemporalUavPass;
                WritePassSRVRaw(srvPass, 0u, srcTex, DXGI_FORMAT_R16G16B16A16_FLOAT);
                WritePassSRV(srvPass, 1u, histRead, DXGI_FORMAT_R16G16B16A16_FLOAT);
                WritePassSRVRaw(srvPass, 2u, desc.gbufferNormalTex, DXGI_FORMAT_R16G16B16A16_FLOAT);
                WritePassSRV(srvPass, 3u, metaRead, DXGI_FORMAT_R16G16B16A16_FLOAT);
                WritePassSRVRaw(srvPass, 4u, desc.gbufferMaterialTex, DXGI_FORMAT_R8G8B8A8_UNORM);
                WritePassSRV(srvPass, 5u, materialRead, DXGI_FORMAT_R16G16B16A16_FLOAT);
                auto writeTemporalUav = [&](UINT s, Resource& tex) {
                    D3D12_CPU_DESCRIPTOR_HANDLE h = m_descHeap.GetCPUDescriptorHandleForHeapStart();
                    h.ptr += (PassSrvBase(uavPass) + s) * m_descIncrementSize;
                    CreateTex2DUav(dev, tex.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, h);
                };
                writeTemporalUav(0u, histWrite);
                writeTemporalUav(1u, metaWrite);
                writeTemporalUav(2u, materialWrite);

                ReflectionTemporalReprojectionConstants reprojection{};
                memcpy(reprojection.invVP, desc.frameDesc.inverseViewProjection, 64);
                memcpy(reprojection.prevVP, m_prevVP, 64);
                memcpy(reprojection.cameraPos, desc.frameDesc.cameraPosition, sizeof(reprojection.cameraPos));
                memcpy(reprojection.prevCameraPos, m_prevReflectionCameraPos, sizeof(reprojection.prevCameraPos));
                const UINT64 reprojectionOffset = kReSTIRColorTemporalCbufSlot * kReSTIRCbufSlotSize;
                memcpy(m_restirConstantsMapped + reprojectionOffset, &reprojection, sizeof(reprojection));

                D3D12_RESOURCE_BARRIER pre[] = {
                    MakeTransition(histWrite.Get(),     kSrv, kUav),
                    MakeTransition(metaWrite.Get(),     kSrv, kUav),
                    MakeTransition(materialWrite.Get(), kSrv, kUav),
                };
                cl->ResourceBarrier(_countof(pre), pre);

                cl->SetPipelineState(m_reflTemporalPso);
                cl->SetComputeRootSignature(m_reflTemporalRootSignature);
                const float alpha = firstFrame ? 1.0f
                                  : (desc.cameraChanged ? desc.motionAlpha : desc.temporalAlpha);
                const uint32_t gbufferWidth  = desc.gbufferWidth  != 0u ? desc.gbufferWidth  : desc.width;
                const uint32_t gbufferHeight = desc.gbufferHeight != 0u ? desc.gbufferHeight : desc.height;
                uint32_t constants[7] = {
                    *reinterpret_cast<const uint32_t*>(&alpha),
                    desc.width,
                    desc.height,
                    1u,
                    gbufferWidth,
                    gbufferHeight,
                    1u,
                };
                cl->SetComputeRoot32BitConstants(0, 7, constants, 0);
                cl->SetComputeRootDescriptorTable(1, PassSrvGpu(srvPass));
                cl->SetComputeRootDescriptorTable(2, PassSrvGpu(uavPass));
                cl->SetComputeRootConstantBufferView(3, cbBase + reprojectionOffset);
#if defined(_DEBUG)
                DebugIncrementDispatchCount();
#endif
                cl->Dispatch(gx, gy, 1u);

                D3D12_RESOURCE_BARRIER post[] = {
                    MakeTransition(histWrite.Get(),     kUav, kSrv),
                    MakeTransition(metaWrite.Get(),     kUav, kSrv),
                    MakeTransition(materialWrite.Get(), kUav, kSrv),
                };
                cl->ResourceBarrier(_countof(post), post);
                cl->SetComputeRootSignature(m_restirRootSignature);

                srcTex = histWrite.Get();
                m_reflHistoryPingA = !m_reflHistoryPingA;
                colorTemporalRan = true;
            }
        }
        if (!colorTemporalRan)
        {
            // Next enable starts from that frame instead of a stale image (no realloc:
            // the GPU may still be reading the textures).
            m_reflHistoryOwner = ReflectionHistoryOwner::None;
        }

        // =========================================================================
        // Copy the final result (temporal history, NRD output or shadedColor) → outTexture + prevColor
        // =========================================================================
        {
            D3D12_RESOURCE_BARRIER pre[] = {
                MakeTransition(srcTex,                   kSrv,                               kCopySrc),
                MakeTransition(outTexture.Get(),         D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kCopyDst),
                MakeTransition(m_prevColorTexture.Get(), kSrv,                               kCopyDst),
            };
            cl->ResourceBarrier(3, pre);

            cl->CopyResource(outTexture.Get(),         srcTex);
            cl->CopyResource(m_prevColorTexture.Get(), srcTex);

            D3D12_RESOURCE_BARRIER post[] = {
                MakeTransition(srcTex,                   kCopySrc, kSrv),
                MakeTransition(outTexture.Get(),         kCopyDst, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                MakeTransition(m_prevColorTexture.Get(), kCopyDst, kSrv),
            };
            cl->ResourceBarrier(3, post);
        }

        // =========================================================================
        // Copy gBuffer → prevGBuffer for next frame reprojection
        // =========================================================================
        {
            D3D12_RESOURCE_BARRIER pre[] = {
                MakeTransition(m_gBufferTexture.Get(),     kSrv, kCopySrc),
                MakeTransition(m_prevGBufferTexture.Get(), kSrv, kCopyDst),
            };
            cl->ResourceBarrier(2, pre);

            cl->CopyResource(m_prevGBufferTexture.Get(), m_gBufferTexture.Get());

            D3D12_RESOURCE_BARRIER post[] = {
                MakeTransition(m_gBufferTexture.Get(),     kCopySrc, kSrv),
                MakeTransition(m_prevGBufferTexture.Get(), kCopyDst, kSrv),
            };
            cl->ResourceBarrier(2, post);
        }

        // =========================================================================
        // Advance per-frame state
        // =========================================================================
        ++m_restirFrameIndex;
        Math::Invert4x4(desc.frameDesc.inverseViewProjection, m_prevVP);
        m_prevReflectionCameraPos[0] = desc.frameDesc.cameraPosition[0];
        m_prevReflectionCameraPos[1] = desc.frameDesc.cameraPosition[1];
        m_prevReflectionCameraPos[2] = desc.frameDesc.cameraPosition[2];

        outStats.usingHardwarePath = false;
        outStats.renderWidth  = desc.width;
        outStats.renderHeight = desc.height;
        return true;
    }

    // =========================================================================
    // RenderShadowReSTIR
    // Dispatches SWRT_Shadow_ReSTIR_CS on the raster GBufferNormal (desc.gbufferNormalTex,
    // NON_PIXEL_SHADER_RESOURCE) for the deferred lighting pass.
    // outTexture: UAV on entry/exit (R16G16B16A16_FLOAT).
    // =========================================================================

    bool GpuSoftwareRayTracer::RenderShadowReSTIR(const ReflectionTextureDesc& desc,
                                                   IRHIDevice& device,
                                                   CommandList& cmdList,
                                                   Resource& outTexture,
                                                   RayTracingRuntimeStats& outStats)
    {
        (void)outStats;
        if (!m_restirPipelineReady || !m_shadowReSTIRPso || !outTexture.IsValid()) return false;
        if (!desc.gbufferNormalTex || !m_lightDataMapped || !m_restirConstantsMapped) return false;
        if (desc.width == 0 || desc.height == 0) return false;

        ID3D12Device*              dev = device.GetDevice();
        ID3D12GraphicsCommandList* cl  = cmdList.Get();
        if (!dev || !cl) return false;

        // ---- Lights + constants (slot 6 is this pass's own) ----
        // The light buffer is shared with the reflection path, which uploads the same lists
        // in the same frame. Both buffers are single-buffered across frames in flight (existing debt).
        uint32_t nPt = 0, nSp = 0;
        UploadReSTIRLights(desc, nPt, nSp);
        {
            ReSTIRFrameConstants c{};
            FillReSTIRConstants(desc, 1.0f, c);
            c.pointLightCount = nPt;
            c.spotLightCount  = nSp;
            c.frameIndex      = m_restirShadowFrameIndex;
            memcpy(m_restirConstantsMapped + 6u * kReSTIRCbufSlotSize, &c, sizeof(c));
        }

        // ---- Common setup ----
        const UINT gx = (desc.width  + 15u) / 16u;
        const UINT gy = (desc.height + 15u) / 16u;

        ID3D12DescriptorHeap* heaps[] = { m_descHeap.Get() };
        cl->SetDescriptorHeaps(1, heaps);
        cl->SetComputeRootSignature(m_restirRootSignature);

        const D3D12_GPU_DESCRIPTOR_HANDLE heapGpuStart =
            m_descHeap.GetGPUDescriptorHandleForHeapStart();

        D3D12_GPU_DESCRIPTOR_HANDLE bvhGpu = heapGpuStart;  // slots 0-5

        // Dedicated pass slots, double-buffered by frame: the fixed scratch slots 8-14 are
        // rewritten by AO / Legacy passes in the same frame, and the GPU reads descriptors at
        // execution time, so sharing them would hand this dispatch another pass's textures.
        // Slots 1-3 and UAV 1-2 stay null from Initialize.
        const UINT passBase = kReSTIRPassDescBase
            + (m_restirShadowFrameIndex & 1u) * kReSTIRPassCount * kReSTIRPassDescStride
            + kReSTIRShadowPass * kReSTIRPassDescStride;
        {
            D3D12_CPU_DESCRIPTOR_HANDLE h = m_descHeap.GetCPUDescriptorHandleForHeapStart();
            h.ptr += passBase * m_descIncrementSize;
            CreateTex2DSrv(dev, desc.gbufferNormalTex, DXGI_FORMAT_R16G16B16A16_FLOAT, h);
            h.ptr += 4u * m_descIncrementSize;
            CreateTex2DUav(dev, outTexture.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, h);
        }
        D3D12_GPU_DESCRIPTOR_HANDLE srvGpu = heapGpuStart;
        srvGpu.ptr += passBase * m_descIncrementSize;
        D3D12_GPU_DESCRIPTOR_HANDLE uavGpu = srvGpu;
        uavGpu.ptr += 4u * m_descIncrementSize;

        const D3D12_GPU_VIRTUAL_ADDRESS cbSlot6 =
            m_restirConstantsBuffer.GetGPUVirtualAddress() + 6u * kReSTIRCbufSlotSize;
        const D3D12_GPU_VIRTUAL_ADDRESS ptLightsVA =
            m_lightDataBuffer.GetGPUVirtualAddress();
        const D3D12_GPU_VIRTUAL_ADDRESS spLightsVA =
            ptLightsVA + kMaxPointLights * sizeof(GpuPointLightRT);
        constexpr D3D12_GPU_VIRTUAL_ADDRESS kNullVA = 0ull;
        ++m_restirShadowFrameIndex;

        // ---- Bind and dispatch ----
        cl->SetPipelineState(m_shadowReSTIRPso);
        cl->SetComputeRootConstantBufferView (0, cbSlot6);
        cl->SetComputeRootDescriptorTable    (1, bvhGpu);
        cl->SetComputeRootDescriptorTable    (2, srvGpu);
        cl->SetComputeRootDescriptorTable    (3, uavGpu);
        cl->SetComputeRootShaderResourceView (4, ptLightsVA);
        cl->SetComputeRootShaderResourceView (5, spLightsVA);
        cl->SetComputeRootShaderResourceView (6, kNullVA);
        cl->SetComputeRootUnorderedAccessView(7, kNullVA);
        cl->SetComputeRootShaderResourceView (8, kNullVA);
#if defined(_DEBUG)
        DebugIncrementDispatchCount();
        {
            char buf[256];
            snprintf(buf, sizeof(buf),
                "[DispatchDiag] idx=%u pass=ReSTIR_Shadow lightBufValid=%d lightVA=0x%llX\n",
                DebugGetDispatchCount(), m_lightDataBuffer.IsValid() ? 1 : 0,
                (unsigned long long)ptLightsVA);
            DebugLog(buf);
        }
#endif
        cl->Dispatch(gx, gy, 1u);

        return true;
    }

    // =========================================================================
    // RenderReSTIRGI
    // SWRT_ReSTIR_GI_CS: CS_ReSTIRGI_Temporal (initial sample + temporal reuse into this frame's
    // reservoir buffer), then CS_ReSTIRGI_Spatial (spatial reuse, writes outTexture).
    // outTexture: UAV on entry/exit (R16G16B16A16_FLOAT).
    // =========================================================================

    bool GpuSoftwareRayTracer::RenderReSTIRGI(const ReflectionTextureDesc& desc,
                                              IRHIDevice& device,
                                              CommandList& cmdList,
                                              Resource& outTexture,
                                              bool temporal,
                                              uint32_t spatialSamples)
    {
        if (!m_restirPipelineReady || !IsReSTIRGIReady() || !outTexture.IsValid()) return false;
        if (!desc.gbufferNormalTex || !m_restirConstantsMapped) return false;
        if (desc.width == 0 || desc.height == 0) return false;

        ID3D12Device*              dev = device.GetDevice();
        ID3D12GraphicsCommandList* cl  = cmdList.Get();
        if (!dev || !cl) return false;

        constexpr auto kSrv = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
        constexpr auto kUav = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;

        // ---- Reservoirs (recreated on resize; history starts empty) ----
        if (m_restirGIWidth != desc.width || m_restirGIHeight != desc.height ||
            !m_restirGIReservoir[0].IsValid() || !m_restirGIReservoir[1].IsValid())
        {
            m_restirGIReservoir[0].Reset();
            m_restirGIReservoir[1].Reset();
            m_restirGIWidth = m_restirGIHeight = 0;
            m_restirGIHistoryValid = false;
            const UINT64 bytes = (UINT64)desc.width * desc.height * kReSTIRGIReservoirStride;
            if (!CreateUavBuffer(device, bytes, kSrv, m_restirGIReservoir[0]) ||
                !CreateUavBuffer(device, bytes, kSrv, m_restirGIReservoir[1]))
            {
                m_restirGIReservoir[0].Reset();
                m_restirGIReservoir[1].Reset();
                DebugLog("GpuSWRT ReSTIR GI: reservoir allocation failed.\n");
                return false;
            }
            m_restirGIWidth  = desc.width;
            m_restirGIHeight = desc.height;
            char buf[160];
            snprintf(buf, sizeof(buf), "GpuSWRT ReSTIR GI: reservoirs allocated %ux%u (%llu bytes x2)\n",
                     desc.width, desc.height, (unsigned long long)bytes);
            DebugLog(buf);
        }

        // ---- Constants (slots 8/9 alternate so last frame's are not overwritten in flight) ----
        const uint32_t frameIdx = m_restirGIFrameIndex;
        float currentVP[16]{};
        const bool vpValid = Math::Invert4x4(desc.frameDesc.inverseViewProjection, currentVP);
        const uint32_t cbSlot = kReSTIRGICbufSlot + (frameIdx & 1u);
        {
            ReSTIRFrameConstants c{};
            // stepWidth = spatial radius in pixels (Ouyang et al. 2021 use 30 px).
            FillReSTIRConstants(desc, 30.0f, c);
            memcpy(c.prevVP, m_restirGIPrevVP, sizeof(c.prevVP));
            c.frameIndex      = frameIdx;
            c.phiNormal       = 0.9f;   // min cos between receiver normals
            c.phiDepth        = 0.1f;   // max position / distance difference relative to camera distance
            c.pointLightCount = 0u;
            c.spotLightCount  = 0u;
            c.cbPad0 = (temporal && m_restirGIHistoryValid) ? 1u : 0u;  // history valid
            c.cbPad1 = 20u;                                             // max M (paper: 20-30)
            c.cbPad2[0] = spatialSamples;
            memcpy(m_restirConstantsMapped + cbSlot * kReSTIRCbufSlotSize, &c, sizeof(c));
        }

        // ---- Descriptors: dedicated pass slot, double-buffered by frame ----
        const UINT passBase = kReSTIRPassDescBase
            + (frameIdx & 1u) * kReSTIRPassCount * kReSTIRPassDescStride
            + kReSTIRGIPass * kReSTIRPassDescStride;
        {
            D3D12_CPU_DESCRIPTOR_HANDLE h = m_descHeap.GetCPUDescriptorHandleForHeapStart();
            h.ptr += passBase * m_descIncrementSize;
            CreateTex2DSrv(dev, desc.gbufferNormalTex, DXGI_FORMAT_R16G16B16A16_FLOAT, h);
            h.ptr += 4u * m_descIncrementSize;
            CreateTex2DUav(dev, outTexture.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT, h);
        }

        ID3D12DescriptorHeap* heaps[] = { m_descHeap.Get() };
        cl->SetDescriptorHeaps(1, heaps);
        cl->SetComputeRootSignature(m_restirRootSignature);
        const D3D12_GPU_DESCRIPTOR_HANDLE heapGpuStart = m_descHeap.GetGPUDescriptorHandleForHeapStart();
        D3D12_GPU_DESCRIPTOR_HANDLE srvGpu = heapGpuStart;
        srvGpu.ptr += passBase * m_descIncrementSize;
        D3D12_GPU_DESCRIPTOR_HANDLE uavGpu = srvGpu;
        uavGpu.ptr += 4u * m_descIncrementSize;
        const D3D12_GPU_VIRTUAL_ADDRESS cbVA =
            m_restirConstantsBuffer.GetGPUVirtualAddress() + cbSlot * kReSTIRCbufSlotSize;
        constexpr D3D12_GPU_VIRTUAL_ADDRESS kNullVA = 0ull;

        const uint32_t writeIdx = frameIdx & 1u;
        const uint32_t prevIdx  = writeIdx ^ 1u;
        const UINT gx = (desc.width  + 15u) / 16u;
        const UINT gy = (desc.height + 15u) / 16u;

        auto BindRoots = [&](D3D12_GPU_VIRTUAL_ADDRESS reservoirInVA, D3D12_GPU_VIRTUAL_ADDRESS reservoirOutVA) {
            cl->SetComputeRootConstantBufferView (0, cbVA);
            cl->SetComputeRootDescriptorTable    (1, heapGpuStart);  // BVH slots 0-5
            cl->SetComputeRootDescriptorTable    (2, srvGpu);
            cl->SetComputeRootDescriptorTable    (3, uavGpu);
            cl->SetComputeRootShaderResourceView (4, kNullVA);       // lights unused
            cl->SetComputeRootShaderResourceView (5, kNullVA);
            cl->SetComputeRootShaderResourceView (6, reservoirInVA);
            cl->SetComputeRootUnorderedAccessView(7, reservoirOutVA);
            cl->SetComputeRootShaderResourceView (8, kNullVA);
        };

        // ---- Pass 1: initial sample + temporal reuse -> reservoir[writeIdx] ----
        {
            D3D12_RESOURCE_BARRIER pre = MakeTransition(m_restirGIReservoir[writeIdx].Get(), kSrv, kUav);
            cl->ResourceBarrier(1, &pre);
            cl->SetPipelineState(m_restirGITemporalPso);
            BindRoots(m_restirGIReservoir[prevIdx].GetGPUVirtualAddress(),
                      m_restirGIReservoir[writeIdx].GetGPUVirtualAddress());
#if defined(_DEBUG)
            DebugIncrementDispatchCount();
#endif
            cl->Dispatch(gx, gy, 1u);
            D3D12_RESOURCE_BARRIER post = MakeTransition(m_restirGIReservoir[writeIdx].Get(), kUav, kSrv);
            cl->ResourceBarrier(1, &post);
        }

        // ---- Pass 2: spatial reuse + visibility -> outTexture ----
        {
            cl->SetPipelineState(m_restirGISpatialPso);
            BindRoots(m_restirGIReservoir[writeIdx].GetGPUVirtualAddress(), kNullVA);
#if defined(_DEBUG)
            DebugIncrementDispatchCount();
#endif
            cl->Dispatch(gx, gy, 1u);
        }

        if (vpValid) {
            memcpy(m_restirGIPrevVP, currentVP, sizeof(m_restirGIPrevVP));
        }
        // Without a valid view-projection the reprojection would land anywhere: drop the history.
        m_restirGIHistoryValid = vpValid;
        ++m_restirGIFrameIndex;
        return true;
    }

    // =========================================================================
    // RenderReflectionTexture
    // =========================================================================


    bool GpuSoftwareRayTracer::PrepareReSTIRFrame(const ReflectionTextureDesc& desc,
                                                  IRHIDevice& device,
                                                  CommandList& cmdList,
                                                  Resource& scratchTexture,
                                                  RayTracingRuntimeStats& outStats)
    {
        if (m_swrtMode != SwrtMode::ReSTIR || !m_restirPipelineReady) {
            return false;
        }
        return RenderReflectionTextureReSTIR(desc, device, cmdList, scratchTexture, outStats);
    }

} // namespace SasamiEngine::Renderer
