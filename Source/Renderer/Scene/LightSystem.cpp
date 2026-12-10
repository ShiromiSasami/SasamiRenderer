// =============================================================================
// LightSystem.cpp
// ライトデータの管理と GPU バッファへのアップロード実装。
//
// 【データフロー】
//   CPU (m_pointLights etc.)
//     → EnsureLightBuffers() でアップロードバッファを確保・拡張
//     → UpdateFrameLighting() でライトデータを書き込み
//     → ExecuteShadowPass() でシャドウマップを描画
//     → DeferredLightingRenderPass が SRV を参照してライティングを実行
// =============================================================================

#include "Renderer/Scene/LightSystem.h"
#include "Renderer/Scene/ShadowMapManager.h"

#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <limits>

import Sasami.Common;
#include "Renderer/Scene/IesProfile.h"
#include "Renderer/Scene/LightCBData.h"
#include "Renderer/Utilities/ResourceUploadUtility.h"
#include "d3dx12.h"
#include "ltc/LtcGgxTables.h"

namespace
{
    // =========================================================================
    // GPU 転送用ライト構造体
    // シェーダー側の StructuredBuffer レイアウトと一致する必要がある。
    // RayTracing.hlsl の PointLightData / SpotLightData と対応。
    // =========================================================================

    // ポイントライト GPU レイアウト（32 バイト）
    struct PointLightGPU
    {
        float posRange[4];       // xyz: ワールド座標, w: 有効半径
        float colorIntensity[4]; // rgb: 色（線形）, w: 強度スカラー
    };

    // スポットライト GPU レイアウト（64 バイト）
    struct SpotLightGPU
    {
        float posRange[4];       // xyz: ワールド座標, w: 有効半径
        float dirCosInner[4];    // xyz: 照射方向（正規化）, w: コーン内角のコサイン値
        float colorIntensity[4]; // rgb: 色（線形）, w: 強度スカラー
        float params[4];         // x: コーン外角のコサイン値, yzw: 未使用
    };

    using SasamiEngine::Common::Math::Clamp01;
}

namespace SasamiEngine::inline Renderer::Scene
{
    // =========================================================================
    // Initialize
    // アプリ起動時に 1 回だけ呼ぶ。
    // シャドウマップ SRV のディスクリプタスロットを確保する。
    // まだテクスチャは作らない（EnsureShadowResources() で遅延生成）。
    // =========================================================================
    bool LightSystem::Initialize(IRHIDevice& device, const AllocateSrvRangeCallback& allocateSrvRange)
    {
        ScopedPerfTimer perfTimer("LightSystem::Initialize");
        m_device = &device;

        if (!m_shadowMapManager.Initialize(device, allocateSrvRange)) {
            return false;
        }

        // LTC GGX tables for area lights: written once, read as StructuredBuffer<float4> t26.
        // A failure only leaves area lights unlit (the deferred pass skips them without the table).
        {
            constexpr size_t table1Bytes = sizeof(Ltc::kGgxTable1);
            constexpr size_t table2Bytes = sizeof(Ltc::kGgxTable2);
            void* mapped = nullptr;
            if (ResourceUploadUtility::CreateUploadBuffer(device, table1Bytes + table2Bytes, m_ltcTable, &mapped) && mapped) {
                std::memcpy(mapped, Ltc::kGgxTable1, table1Bytes);
                std::memcpy(static_cast<uint8_t*>(mapped) + table1Bytes, Ltc::kGgxTable2, table2Bytes);
                m_ltcTable.Unmap(0, nullptr);
            } else {
                m_ltcTable.Reset();
                DebugLog("LightSystem::Initialize: LTC table buffer creation failed; area lights are off.\n");
            }
        }

        // IES profile slots (t27), filled by LoadIesProfile. A failure only makes every IES load fail.
        {
            void* mapped = nullptr;
            constexpr std::uint64_t bytes = static_cast<std::uint64_t>(kMaxIesProfiles) * IesProfile::kValueCount * sizeof(float);
            if (ResourceUploadUtility::CreateUploadBuffer(device, bytes, m_iesProfiles, &mapped) && mapped) {
                m_iesProfilesMapped = static_cast<float*>(mapped);
                std::memset(mapped, 0, static_cast<size_t>(bytes));
            } else {
                m_iesProfiles.Reset();
                DebugLog("LightSystem::Initialize: IES profile buffer creation failed; IES profiles are off.\n");
            }
        }

        return true;
    }

    uint32_t LightSystem::LoadIesProfile(const std::string& path, std::string* error)
    {
        auto it = m_iesProfileByPath.find(path);
        if (it == m_iesProfileByPath.end()) {
            uint32_t slot = 0;
            std::string reason;
            IesProfile profile;
            // Real IES files are a few KB to a few hundred KB; the cap keeps a wrong path from reading a huge file.
            constexpr std::streamoff kMaxIesFileBytes = 4 << 20;
            std::ifstream file(path, std::ios::binary | std::ios::ate);
            if (!m_iesProfilesMapped) {
                reason = "IES profile buffer is missing";
            } else if (m_iesProfileCount >= kMaxIesProfiles) {
                reason = "all " + std::to_string(kMaxIesProfiles) + " IES slots are used";
            } else if (!file.is_open()) {
                reason = "cannot open " + path;
            } else if (file.tellg() > kMaxIesFileBytes) {
                reason = "file is larger than 4 MiB";
            } else {
                file.seekg(0);
                const std::string text((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
                if (ParseIesProfile(text, profile, reason)) {
                    std::memcpy(m_iesProfilesMapped + static_cast<size_t>(m_iesProfileCount) * IesProfile::kValueCount,
                                profile.values.data(), IesProfile::kValueCount * sizeof(float));
                    slot = ++m_iesProfileCount;
                }
            }
            DebugLog(("[IES] " + path + (slot != 0 ? " -> slot " + std::to_string(slot) + " (vertical "
                          + std::to_string(profile.verticalAngles) + ", horizontal " + std::to_string(profile.horizontalAngles)
                          + ", peak " + std::to_string(profile.peakCandela) + " cd)\n"
                                                    : " failed: " + reason + "\n")).c_str());
            it = m_iesProfileByPath.emplace(path, std::make_pair(slot, reason)).first;
        }
        if (it->second.first == 0 && error) {
            *error = it->second.second;
        }
        return it->second.first;
    }

    // =========================================================================
    // InitializeFrameResources
    // フレームバッファリング数分（通常 2）だけ呼ぶ。
    // 各フレームの定数バッファと StructuredBuffer 用アップロードバッファを確保する。
    // =========================================================================
    bool LightSystem::InitializeFrameResources(FrameResources& frame, const AllocateSrvRangeCallback& allocateSrvRange)
    {
        if (!m_device || !allocateSrvRange) {
            return false;
        }

        // --- 定数バッファ（LightCBData）確保 ---
        // D3D12 の定数バッファは 256 バイトアラインが必須。
        const UINT lightCbStride = (sizeof(LightCBLayout::LightCBData) + 255u) & ~255u;
        const UINT lightCbSize = lightCbStride * FrameResources::MAX_VIEWS;
        frame.lightCbStride = lightCbStride;
        frame.viewSlot = 0;
        if (m_device->GetCapabilities().supportsRhiResourceCreation) {
            RhiBufferDesc cbDesc{};
            cbDesc.sizeInBytes = lightCbSize;
            cbDesc.usage = RhiBufferUsageFlags::Constant;
            cbDesc.memoryUsage = RhiMemoryUsage::CpuToGpu;
            cbDesc.initialState = RhiResourceState::Common;
            frame.lightCBHandle = m_device->CreateRhiBuffer(cbDesc);
            frame.lightCBCompat = m_device->GetD3D12CompatibilityResource(frame.lightCBHandle);
            if (frame.lightCBCompat) {
                const D3D12_RANGE emptyRange{ 0, 0 };
                if (FAILED(frame.lightCBCompat->Map(0, &emptyRange, &frame.lightCBPtr)) || !frame.lightCBPtr) {
                    frame.lightCBPtr = nullptr;
                    frame.lightCBCompat = nullptr;
                    m_device->DestroyRhiResource(frame.lightCBHandle);
                    frame.lightCBHandle = {};
                }
            }
            if (!frame.lightCBCompat && frame.lightCBHandle.IsValid()) {
                m_device->DestroyRhiResource(frame.lightCBHandle);
                frame.lightCBHandle = {};
            }
        }
        if (!frame.lightCBPtr &&
            !ResourceUploadUtility::CreateUploadBuffer(*m_device, lightCbSize, frame.lightCB, &frame.lightCBPtr)) {
            DebugLogDialog("LightSystem::InitializeFrameResources: Light CB creation failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }

        // --- ポイントライト・スポットライト SRV スロットを 2 つ確保 ---
        // t6 = ポイントライト StructuredBuffer, t7 = スポットライト StructuredBuffer
        const UINT inc = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        CpuDescriptorHandle lightSrvCpu{};
        GpuDescriptorHandle lightSrvGpu{};
        if (!allocateSrvRange(2, lightSrvCpu, lightSrvGpu)) {
            DebugLogDialog("LightSystem::InitializeFrameResources: SRV allocation failed for light buffers.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }

        frame.pointSrvCpu  = lightSrvCpu;
        frame.spotSrvCpu   = { lightSrvCpu.ptr + static_cast<SIZE_T>(inc) }; // 隣のスロット
        frame.lightSrvTable = lightSrvGpu; // ディスクリプタテーブルの先頭

        // --- 面光源バッファ（固定 kMaxAreaLights 件、root SRV t25）---
        // 失敗しても面光源が描かれないだけなので初期化は止めない。
        if (!ResourceUploadUtility::CreateUploadBuffer(*m_device, static_cast<std::uint64_t>(kMaxAreaLights) * 64u,
                                                       frame.areaLightBuffer, &frame.areaLightBufferPtr)) {
            frame.areaLightBuffer.Reset();
            frame.areaLightBufferPtr = nullptr;
            DebugLog("LightSystem::InitializeFrameResources: area light buffer creation failed; area lights are off.\n");
        }
        return true;
    }

    // =========================================================================
    // ShutdownFrameResources
    // フレームリソースを解放する。アプリ終了時またはリサイズ時に呼ぶ。
    // アップロードバッファは永続 Map しているので Unmap してから解放する。
    // =========================================================================
    void LightSystem::ShutdownFrameResources(FrameResources& frame)
    {
        if (frame.lightCBPtr) {
            if (Resource* lightCB = frame.GetLightCBResource(); lightCB && lightCB->IsValid()) {
                lightCB->Unmap(0, nullptr);
            }
            frame.lightCBPtr = nullptr;
        }

        if (frame.pointLightBufferPtr) {
            if (Resource* pointBuffer = frame.GetPointLightResource(); pointBuffer && pointBuffer->IsValid()) {
                pointBuffer->Unmap(0, nullptr);
            }
            frame.pointLightBufferPtr = nullptr;
        }

        if (frame.spotLightBufferPtr) {
            if (Resource* spotBuffer = frame.GetSpotLightResource(); spotBuffer && spotBuffer->IsValid()) {
                spotBuffer->Unmap(0, nullptr);
            }
            frame.spotLightBufferPtr = nullptr;
        }

        if (frame.areaLightBufferPtr && frame.areaLightBuffer.IsValid()) {
            frame.areaLightBuffer.Unmap(0, nullptr);
        }
        frame.areaLightBufferPtr = nullptr;
        frame.areaLightBuffer.Reset();

        frame.lightCB.Reset();
        frame.pointLightBuffer.Reset();
        frame.spotLightBuffer.Reset();
        if (m_device && frame.lightCBHandle.IsValid()) {
            m_device->DestroyRhiResource(frame.lightCBHandle);
        }
        if (m_device && frame.pointLightBufferHandle.IsValid()) {
            m_device->DestroyRhiResource(frame.pointLightBufferHandle);
        }
        if (m_device && frame.spotLightBufferHandle.IsValid()) {
            m_device->DestroyRhiResource(frame.spotLightBufferHandle);
        }
        frame.lightCBHandle = {};
        frame.pointLightBufferHandle = {};
        frame.spotLightBufferHandle = {};
        frame.lightCBCompat = nullptr;
        frame.pointLightBufferCompat = nullptr;
        frame.spotLightBufferCompat = nullptr;
        frame.pointLightCapacity = 0;
        frame.spotLightCapacity  = 0;
        frame.pointSrvCpu  = {};
        frame.spotSrvCpu   = {};
        frame.lightSrvTable = {};
    }

    // =========================================================================
    // EnsureLightBuffers（プライベート）
    // ポイントライト・スポットライトの StructuredBuffer を必要なサイズに拡張する。
    // 現在の容量が足りない場合のみ再確保する（2 倍成長で再確保回数を抑える）。
    // =========================================================================
    void LightSystem::EnsureLightBuffers(FrameResources& frame, size_t pointCount, size_t spotCount)
    {
        if (!m_device) {
            return;
        }

        // 現在の容量から必要な容量まで 2 倍ずつ成長させる
        auto growCapacity = [](UINT current, UINT required) -> UINT {
            UINT cap = (current > 0) ? current : 1u;
            while (cap < required) {
                cap *= 2u;
            }
            return cap;
        };

        // 空でも最低 1 要素は確保する（SRV 作成に 0 要素は不可）
        const UINT requiredPoint = (pointCount > 0) ? static_cast<UINT>(pointCount) : 1u;
        const UINT requiredSpot  = (spotCount  > 0) ? static_cast<UINT>(spotCount)  : 1u;

        // --- ポイントライトバッファ拡張 ---
        if (requiredPoint > frame.pointLightCapacity) {
            frame.pointLightCapacity = growCapacity(frame.pointLightCapacity, requiredPoint);
            if (frame.pointLightBufferPtr) {
                if (Resource* pointBuffer = frame.GetPointLightResource(); pointBuffer && pointBuffer->IsValid()) {
                    pointBuffer->Unmap(0, nullptr);
                }
            }
            frame.pointLightBuffer.Reset();
            if (frame.pointLightBufferHandle.IsValid()) {
                m_device->DestroyRhiResource(frame.pointLightBufferHandle);
            }
            frame.pointLightBufferHandle = {};
            frame.pointLightBufferCompat = nullptr;
            frame.pointLightBufferPtr = nullptr;

            const UINT64 byteSize = static_cast<UINT64>(frame.pointLightCapacity) * sizeof(PointLightGPU);
            if (m_device->GetCapabilities().supportsRhiResourceCreation) {
                RhiBufferDesc bufferDesc{};
                bufferDesc.sizeInBytes = byteSize;
                bufferDesc.strideInBytes = sizeof(PointLightGPU);
                bufferDesc.usage = RhiBufferUsageFlags::Structured | RhiBufferUsageFlags::ShaderResource;
                bufferDesc.memoryUsage = RhiMemoryUsage::CpuToGpu;
                bufferDesc.initialState = RhiResourceState::ShaderResource;
                frame.pointLightBufferHandle = m_device->CreateRhiBuffer(bufferDesc);
                frame.pointLightBufferCompat = m_device->GetD3D12CompatibilityResource(frame.pointLightBufferHandle);
                if (frame.pointLightBufferCompat) {
                    const D3D12_RANGE emptyRange{ 0, 0 };
                    if (FAILED(frame.pointLightBufferCompat->Map(0, &emptyRange, &frame.pointLightBufferPtr)) || !frame.pointLightBufferPtr) {
                        frame.pointLightBufferPtr = nullptr;
                        frame.pointLightBufferCompat = nullptr;
                        m_device->DestroyRhiResource(frame.pointLightBufferHandle);
                        frame.pointLightBufferHandle = {};
                    }
                }
                if (!frame.pointLightBufferCompat && frame.pointLightBufferHandle.IsValid()) {
                    m_device->DestroyRhiResource(frame.pointLightBufferHandle);
                    frame.pointLightBufferHandle = {};
                }
            }
            if (!frame.pointLightBufferPtr &&
                !ResourceUploadUtility::CreateUploadBuffer(*m_device, byteSize, frame.pointLightBuffer, &frame.pointLightBufferPtr)) {
                frame.pointLightCapacity = 0;
            }
        }

        // --- スポットライトバッファ拡張 ---
        if (requiredSpot > frame.spotLightCapacity) {
            frame.spotLightCapacity = growCapacity(frame.spotLightCapacity, requiredSpot);
            if (frame.spotLightBufferPtr) {
                if (Resource* spotBuffer = frame.GetSpotLightResource(); spotBuffer && spotBuffer->IsValid()) {
                    spotBuffer->Unmap(0, nullptr);
                }
            }
            frame.spotLightBuffer.Reset();
            if (frame.spotLightBufferHandle.IsValid()) {
                m_device->DestroyRhiResource(frame.spotLightBufferHandle);
            }
            frame.spotLightBufferHandle = {};
            frame.spotLightBufferCompat = nullptr;
            frame.spotLightBufferPtr = nullptr;

            const UINT64 byteSize = static_cast<UINT64>(frame.spotLightCapacity) * sizeof(SpotLightGPU);
            if (m_device->GetCapabilities().supportsRhiResourceCreation) {
                RhiBufferDesc bufferDesc{};
                bufferDesc.sizeInBytes = byteSize;
                bufferDesc.strideInBytes = sizeof(SpotLightGPU);
                bufferDesc.usage = RhiBufferUsageFlags::Structured | RhiBufferUsageFlags::ShaderResource;
                bufferDesc.memoryUsage = RhiMemoryUsage::CpuToGpu;
                bufferDesc.initialState = RhiResourceState::ShaderResource;
                frame.spotLightBufferHandle = m_device->CreateRhiBuffer(bufferDesc);
                frame.spotLightBufferCompat = m_device->GetD3D12CompatibilityResource(frame.spotLightBufferHandle);
                if (frame.spotLightBufferCompat) {
                    const D3D12_RANGE emptyRange{ 0, 0 };
                    if (FAILED(frame.spotLightBufferCompat->Map(0, &emptyRange, &frame.spotLightBufferPtr)) || !frame.spotLightBufferPtr) {
                        frame.spotLightBufferPtr = nullptr;
                        frame.spotLightBufferCompat = nullptr;
                        m_device->DestroyRhiResource(frame.spotLightBufferHandle);
                        frame.spotLightBufferHandle = {};
                    }
                }
                if (!frame.spotLightBufferCompat && frame.spotLightBufferHandle.IsValid()) {
                    m_device->DestroyRhiResource(frame.spotLightBufferHandle);
                    frame.spotLightBufferHandle = {};
                }
            }
            if (!frame.spotLightBufferPtr &&
                !ResourceUploadUtility::CreateUploadBuffer(*m_device, byteSize, frame.spotLightBuffer, &frame.spotLightBufferPtr)) {
                frame.spotLightCapacity = 0;
            }
        }

        // --- ポイントライト SRV を作成（バッファが有効な場合）---
        if (frame.pointLightBufferHandle.IsValid()) {
            RhiBufferViewDesc viewDesc{};
            viewDesc.type = RhiBufferViewType::Structured;
            viewDesc.sizeInBytes =
                static_cast<uint64_t>(frame.pointLightCapacity) * sizeof(PointLightGPU);
            viewDesc.strideInBytes = sizeof(PointLightGPU);
            m_device->CreateRhiBufferShaderResourceView(
                frame.pointLightBufferHandle,
                viewDesc,
                RhiCpuDescriptorHandle{ frame.pointSrvCpu.ptr });
        } else if (Resource* pointBuffer = frame.GetPointLightResource(); pointBuffer && pointBuffer->IsValid()) {
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Format = DXGI_FORMAT_UNKNOWN; // 構造化バッファは UNKNOWN
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            srvDesc.Buffer.FirstElement = 0;
            srvDesc.Buffer.NumElements = frame.pointLightCapacity;
            srvDesc.Buffer.StructureByteStride = sizeof(PointLightGPU);
            srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
            m_device->CreateShaderResourceView(*pointBuffer, &srvDesc, frame.pointSrvCpu);
        }

        // --- スポットライト SRV を作成 ---
        if (frame.spotLightBufferHandle.IsValid()) {
            RhiBufferViewDesc viewDesc{};
            viewDesc.type = RhiBufferViewType::Structured;
            viewDesc.sizeInBytes =
                static_cast<uint64_t>(frame.spotLightCapacity) * sizeof(SpotLightGPU);
            viewDesc.strideInBytes = sizeof(SpotLightGPU);
            m_device->CreateRhiBufferShaderResourceView(
                frame.spotLightBufferHandle,
                viewDesc,
                RhiCpuDescriptorHandle{ frame.spotSrvCpu.ptr });
        } else if (Resource* spotBuffer = frame.GetSpotLightResource(); spotBuffer && spotBuffer->IsValid()) {
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Format = DXGI_FORMAT_UNKNOWN;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
            srvDesc.Buffer.FirstElement = 0;
            srvDesc.Buffer.NumElements = frame.spotLightCapacity;
            srvDesc.Buffer.StructureByteStride = sizeof(SpotLightGPU);
            srvDesc.Buffer.Flags = D3D12_BUFFER_SRV_FLAG_NONE;
            m_device->CreateShaderResourceView(*spotBuffer, &srvDesc, frame.spotSrvCpu);
        }
    }

    // =========================================================================
    // BuildShadowPassContext
    // ライトの yaw/pitch/distance などからシャドウカメラの VP 行列を計算する。
    // ExecuteShadowPass() の内部でも呼ばれるが、外部から VP 行列だけ取得したい場合にも使える。
    // =========================================================================
    // Shadow pass execution → LightSystemShadow.cpp

    LightSystem::DirectionalLightSettings LightSystem::GetDirectionalLightSettings() const
    {
        DirectionalLightSettings settings{};
        settings.yaw       = m_lightYaw;
        settings.pitch     = m_lightPitch;
        settings.distance  = m_lightDistance;
        settings.orthoHalf = m_lightOrthoHalf;
        settings.nearZ     = m_lightNear;
        settings.farZ      = m_lightFar;
        settings.color[0]  = m_dirColor[0];
        settings.color[1]  = m_dirColor[1];
        settings.color[2]  = m_dirColor[2];
        settings.intensity = m_dirIntensity;
        settings.shadowMode = m_shadowMode;
        settings.shadowDistance = m_shadowDistance;
        settings.cascadeDistributionExponent = m_cascadeDistributionExponent;
        settings.cascadeBlendFraction = m_cascadeBlendFraction;
        settings.depthRangeMode = m_depthRangeMode;
        settings.depthBias = m_shadowDepthBias;
        settings.slopeScaleBias = m_shadowSlopeScaleBias;
        settings.normalBias = m_shadowNormalBias;
        settings.farBiasScale = m_shadowFarBiasScale;
        settings.contactShadowEnabled = m_contactShadowEnabled;
        settings.vsmLayered = m_vsmLayered;
        return settings;
    }

    void LightSystem::SetDirectionalLightSettings(const DirectionalLightSettings& settings)
    {
        m_lightYaw       = settings.yaw;
        m_lightPitch     = settings.pitch;
        m_lightDistance  = settings.distance;
        m_lightOrthoHalf = settings.orthoHalf;
        m_lightNear      = settings.nearZ;
        m_lightFar       = settings.farZ;
        m_dirColor[0]    = settings.color[0];
        m_dirColor[1]    = settings.color[1];
        m_dirColor[2]    = settings.color[2];
        m_dirIntensity   = settings.intensity;
        m_shadowMode = settings.shadowMode;
        m_shadowDistance = (std::max)(1.0f, settings.shadowDistance);
        m_cascadeDistributionExponent = (std::max)(1.0f, settings.cascadeDistributionExponent);
        m_cascadeBlendFraction = Clamp01(settings.cascadeBlendFraction);
        m_depthRangeMode = settings.depthRangeMode;
        m_shadowDepthBias = settings.depthBias;
        m_shadowSlopeScaleBias = settings.slopeScaleBias;
        m_shadowNormalBias = (std::max)(0.0f, settings.normalBias);
        m_shadowFarBiasScale = (std::max)(1.0f, settings.farBiasScale);
        m_contactShadowEnabled = settings.contactShadowEnabled;
        m_vsmLayered = settings.vsmLayered;
    }
}
