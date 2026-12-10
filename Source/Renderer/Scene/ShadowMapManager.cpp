// =============================================================================
// ShadowMapManager.cpp
// GPU シャドウマップリソース（CSM 深度、スポットシャドウ、VSM）の管理実装。
//
// 【責務】
//   - シャドウマップテクスチャの遅延生成（EnsureXxx メソッド）
//   - DSV / RTV / SRV ディスクリプタヒープの所有と管理
//   - LightSystem が使用するリソースハンドルの提供
// =============================================================================

#include "Renderer/Scene/ShadowMapManager.h"

#include <cmath>
#include <cstdio>

import Sasami.Common;
#include "d3dx12.h"

namespace SasamiEngine::inline Renderer::Scene
{
    namespace
    {
        // DSV-only descriptor heap desc shared by the three shadow-resource Ensure*
        // methods below (only NumDescriptors differs between call sites).
        D3D12_DESCRIPTOR_HEAP_DESC MakeDsvHeapDesc(UINT numDescriptors)
        {
            D3D12_DESCRIPTOR_HEAP_DESC desc = {};
            desc.NumDescriptors = numDescriptors;
            desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV;
            desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
            return desc;
        }
    }

    ShadowMapManager::~ShadowMapManager()
    {
        if (m_device && m_shadowMapHandle.IsValid()) {
            m_device->DestroyRhiResource(m_shadowMapHandle);
        }
        if (m_device && m_localShadowAtlasHandle.IsValid()) {
            m_device->DestroyRhiResource(m_localShadowAtlasHandle);
        }
        if (m_device && m_vsmMapHandle.IsValid()) {
            m_device->DestroyRhiResource(m_vsmMapHandle);
        }
        if (m_device && m_vsmMapTempHandle.IsValid()) {
            m_device->DestroyRhiResource(m_vsmMapTempHandle);
        }
        m_shadowMapHandle = {};
        m_localShadowAtlasHandle = {};
        m_vsmMapHandle = {};
        m_vsmMapTempHandle = {};
    }

    Resource* ShadowMapManager::GetShadowMapResource() const
    {
        return m_shadowMapCompat ? m_shadowMapCompat : const_cast<Resource*>(&m_shadowMap);
    }

    Resource* ShadowMapManager::GetLocalShadowAtlasResource() const
    {
        return m_localShadowAtlasCompat ? m_localShadowAtlasCompat : const_cast<Resource*>(&m_localShadowAtlas);
    }

    Resource* ShadowMapManager::GetVsmMapResource() const
    {
        return m_vsmMapCompat ? m_vsmMapCompat : const_cast<Resource*>(&m_vsmMap);
    }

    Resource* ShadowMapManager::GetVsmMapTempResource() const
    {
        return m_vsmMapTempCompat ? m_vsmMapTempCompat : const_cast<Resource*>(&m_vsmMapTemp);
    }

    // =========================================================================
    // Initialize
    // アプリ起動時に 1 回だけ呼ぶ。
    // シャドウマップ SRV のディスクリプタスロットを確保する。
    // まだテクスチャは作らない（EnsureShadowResources() で遅延生成）。
    // =========================================================================
    bool ShadowMapManager::Initialize(IRHIDevice& device, const AllocateSrvRangeCallback& allocateSrvRange)
    {
        m_device = &device;

        // --- シャドウマップ SRV スロットを予約 ---
        // まだテクスチャが存在しないので null リソースで SRV を登録し、
        // EnsureShadowResources() 呼び出し時に実際のリソースで上書きする。
        CpuDescriptorHandle shadowCpu{};
        GpuDescriptorHandle shadowGpu{};
        if (!allocateSrvRange || !allocateSrvRange(1, shadowCpu, shadowGpu)) {
            DebugLogDialog("ShadowMapManager::Initialize: SRV allocation failed for shadow map.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }
        m_shadowSrvCpu = shadowCpu;
        m_shadowSrv = shadowGpu;

        // Null リソースで仮登録（シェーダーアクセス時はサンプリングされないが
        // ディスクリプタが未初期化のままだと D3D12 バリデーションエラーになる）
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        srvDesc.Texture2DArray.MipLevels = 1;
        srvDesc.Texture2DArray.ArraySize = kDirectionalCascadeCount;
        srvDesc.Texture2DArray.FirstArraySlice = 0;
        Resource nullResource;
        m_device->CreateShaderResourceView(nullResource, &srvDesc, shadowCpu);

        // --- スポットライトシャドウマップ SRV スロットを予約 ---
        CpuDescriptorHandle spotShadowCpu{};
        GpuDescriptorHandle spotShadowGpu{};
        if (!allocateSrvRange(1, spotShadowCpu, spotShadowGpu)) {
            DebugLogDialog("ShadowMapManager::Initialize: SRV allocation failed for spot shadow map.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }
        m_spotShadowSrvCpu = spotShadowCpu;
        m_spotShadowSrv = spotShadowGpu;

        // Null SRV で仮登録（R16_UNORM Texture2DArray、1 スライス）
        // 実体のアトラスは R16_TYPELESS/D16_UNORM で作られ SRV は R16_UNORM
        // （EnsureLocalShadowAtlas を参照）。ここが R32_FLOAT だと、アトラス未生成時の
        // プレースホルダと実体とでフォーマットが食い違う。
        D3D12_SHADER_RESOURCE_VIEW_DESC spotNullSrvDesc = {};
        spotNullSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        spotNullSrvDesc.Format = DXGI_FORMAT_R16_UNORM;
        spotNullSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        spotNullSrvDesc.Texture2DArray.MipLevels = 1;
        spotNullSrvDesc.Texture2DArray.ArraySize = 1;
        spotNullSrvDesc.Texture2DArray.FirstArraySlice = 0;
        Resource spotNullResource;
        m_device->CreateShaderResourceView(spotNullResource, &spotNullSrvDesc, spotShadowCpu);

        // --- ポイントライトシャドウキューブマップ SRV スロットを予約 ---
        CpuDescriptorHandle pointShadowCpu{};
        GpuDescriptorHandle pointShadowGpu{};
        if (!allocateSrvRange(1, pointShadowCpu, pointShadowGpu)) {
            DebugLogDialog("ShadowMapManager::Initialize: SRV allocation failed for point shadow map.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }
        m_pointShadowSrvCpu = pointShadowCpu;
        m_pointShadowSrv = pointShadowGpu;

        // Null SRV で仮登録（R16_UNORM Texture2DArray、1 スライス。実体はスポットと同じアトラス）
        D3D12_SHADER_RESOURCE_VIEW_DESC pointNullSrvDesc = {};
        pointNullSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        pointNullSrvDesc.Format = DXGI_FORMAT_R16_UNORM;
        pointNullSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        pointNullSrvDesc.Texture2DArray.MipLevels = 1;
        pointNullSrvDesc.Texture2DArray.ArraySize = 1;
        pointNullSrvDesc.Texture2DArray.FirstArraySlice = 0;
        Resource pointNullResource;
        m_device->CreateShaderResourceView(pointNullResource, &pointNullSrvDesc, pointShadowCpu);

        // --- VSM シャドウマップ SRV スロットを予約（t13 用）---
        CpuDescriptorHandle vsmSrvCpu{};
        GpuDescriptorHandle vsmSrvGpu{};
        if (!allocateSrvRange(1, vsmSrvCpu, vsmSrvGpu)) {
            DebugLogDialog("ShadowMapManager::Initialize: SRV allocation failed for VSM shadow map.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }
        m_vsmSrvCpu = vsmSrvCpu;
        m_vsmSrv = vsmSrvGpu;

        // Null SRV で仮登録（R16G16B16A16_UNORM Texture2DArray）
        D3D12_SHADER_RESOURCE_VIEW_DESC vsmNullSrvDesc = {};
        vsmNullSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        vsmNullSrvDesc.Format = DXGI_FORMAT_R16G16B16A16_UNORM;
        vsmNullSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        vsmNullSrvDesc.Texture2DArray.MipLevels = 1;
        vsmNullSrvDesc.Texture2DArray.ArraySize = kDirectionalCascadeCount;
        vsmNullSrvDesc.Texture2DArray.FirstArraySlice = 0;
        Resource vsmNullResource;
        m_device->CreateShaderResourceView(vsmNullResource, &vsmNullSrvDesc, vsmSrvCpu);

        // テクスチャを作るまでは配列レイアウトのカスケード配置を返す
        ComputeCascadeRects(m_shadowLayout, m_shadowMapSize, m_cascadeRects, m_shadowTextureWidth, m_shadowTextureHeight);
        return true;
    }

    void ShadowMapManager::ComputeCascadeRects(DirectionalShadowLayout layout,
                                               uint32_t baseSize,
                                               CascadeRect (&outRects)[kDirectionalCascadeCount],
                                               uint32_t& outWidth,
                                               uint32_t& outHeight)
    {
        if (layout == DirectionalShadowLayout::Array) {
            for (uint32_t c = 0; c < kDirectionalCascadeCount; ++c) {
                outRects[c] = { 0u, 0u, baseSize, c };
            }
            outWidth = baseSize;
            outHeight = baseSize;
            return;
        }

        // Near cascades keep the full size; the far two cover more ground per texel anyway and
        // drop to half (task 20260829-todo144: 4096^2 x2 + 2048^2 x2).
        const uint32_t sizes[kDirectionalCascadeCount] = { baseSize, baseSize, baseSize / 2u, baseSize / 2u };
        uint32_t rowWidth = 0;
        for (uint32_t size : sizes) {
            rowWidth = (std::max)(rowWidth, size);
        }
        uint32_t x = 0;
        uint32_t y = 0;
        uint32_t rowHeight = 0;
        for (uint32_t c = 0; c < kDirectionalCascadeCount; ++c) {
            if (x + sizes[c] > rowWidth) {
                y += rowHeight;
                x = 0;
                rowHeight = 0;
            }
            outRects[c] = { x, y, sizes[c], 0u };
            x += sizes[c];
            rowHeight = (std::max)(rowHeight, sizes[c]);
        }
        outWidth = rowWidth;
        outHeight = y + rowHeight;
    }

    const ShadowMapManager::CascadeRect& ShadowMapManager::GetCascadeRect(uint32_t cascadeIndex) const
    {
        return m_cascadeRects[(std::min)(cascadeIndex, kDirectionalCascadeCount - 1u)];
    }

    Viewport ShadowMapManager::GetCascadeViewport(uint32_t cascadeIndex) const
    {
        const CascadeRect& r = GetCascadeRect(cascadeIndex);
        return { static_cast<float>(r.x), static_cast<float>(r.y),
                 static_cast<float>(r.size), static_cast<float>(r.size), 0.0f, 1.0f };
    }

    Rect ShadowMapManager::GetCascadeScissor(uint32_t cascadeIndex) const
    {
        const CascadeRect& r = GetCascadeRect(cascadeIndex);
        return { static_cast<LONG>(r.x), static_cast<LONG>(r.y),
                 static_cast<LONG>(r.x + r.size), static_cast<LONG>(r.y + r.size) };
    }

    uint64_t ShadowMapManager::GetShadowTextureBytes() const
    {
        const uint64_t slices = (m_shadowLayout == DirectionalShadowLayout::Array) ? kDirectionalCascadeCount : 1u;
        return static_cast<uint64_t>(m_shadowTextureWidth) * m_shadowTextureHeight * slices * sizeof(float);
    }

    void ShadowMapManager::ReleaseShadowMap()
    {
        m_shadowMap.Reset();
        if (m_device && m_shadowMapHandle.IsValid()) {
            m_device->DestroyRhiResource(m_shadowMapHandle);
        }
        m_shadowMapHandle = {};
        m_shadowMapCompat = nullptr;
    }

    // =========================================================================
    // EnsureShadowResources
    // シャドウマップテクスチャと DSV を初回アクセス時に遅延生成する。
    // 既に生成済みなら何もしない。
    // =========================================================================
    bool ShadowMapManager::EnsureShadowResources(DirectionalShadowLayout layout)
    {
        if (!m_device) {
            return false;
        }

        // 既に有効なリソースがあればスキップ
        Resource* existingShadowMap = GetShadowMapResource();
        if (existingShadowMap && existingShadowMap->IsValid() && m_dsvHeapShadow.Get()) {
            if (m_shadowLayout == layout) {
                return true;
            }
            // レイアウト切り替え: 実行中のフレームが旧テクスチャを読み終えるまで待ってから解放する
            DebugLog("ShadowMapManager: directional shadow layout change, waiting for the GPU before rebuilding.\n");
            m_device->WaitForGPU();
            ReleaseShadowMap();
            // 作り直しが失敗しても SRV が解放済みテクスチャを指さないよう、Initialize と同じ null SRV に戻す
            D3D12_SHADER_RESOURCE_VIEW_DESC nullSrvDesc = {};
            nullSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            nullSrvDesc.Format = DXGI_FORMAT_R32_FLOAT;
            nullSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            nullSrvDesc.Texture2DArray.MipLevels = 1;
            nullSrvDesc.Texture2DArray.ArraySize = kDirectionalCascadeCount;
            Resource nullResource;
            m_device->CreateShaderResourceView(nullResource, &nullSrvDesc, m_shadowSrvCpu);
        }

        ScopedPerfTimer perfTimer("ShadowMapManager::EnsureShadowResources");

        m_shadowLayout = layout;
        ComputeCascadeRects(layout, m_shadowMapSize, m_cascadeRects, m_shadowTextureWidth, m_shadowTextureHeight);
        const UINT arraySize = (layout == DirectionalShadowLayout::Array) ? kDirectionalCascadeCount : 1u;

        // --- シャドウマップテクスチャを作成 ---
        // DXGI_FORMAT_R32_TYPELESS で作り、DSV では D32_FLOAT、SRV では R32_FLOAT として使う。
        // ALLOW_DEPTH_STENCIL フラグが必要。
        D3D12_RESOURCE_DESC smDesc = {};
        smDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        smDesc.Width = m_shadowTextureWidth;
        smDesc.Height = m_shadowTextureHeight;
        smDesc.DepthOrArraySize = static_cast<UINT16>(arraySize);
        smDesc.MipLevels = 1;
        smDesc.Format = DXGI_FORMAT_R32_TYPELESS;  // DSV と SRV で異なるフォーマットを使うため
        smDesc.SampleDesc.Count = 1;
        smDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        smDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        // 最適クリア値を指定することで GPU ドライバが最適化できる
        D3D12_CLEAR_VALUE clear = {};
        clear.Format = DXGI_FORMAT_D32_FLOAT;
        clear.DepthStencil.Depth = 0.0f; // Reverse-Z: unwritten (far) depth clears to 0.0, near is 1.0
        clear.DepthStencil.Stencil = 0;

        m_shadowMapHandle = {};
        m_shadowMapCompat = nullptr;
        if (m_device->GetCapabilities().supportsRhiResourceCreation) {
            RhiTextureDesc rhiDesc{};
            rhiDesc.dimension = RhiResourceDimension::Texture2D;
            rhiDesc.extent = { m_shadowTextureWidth, m_shadowTextureHeight, 1u };
            rhiDesc.mipLevels = 1u;
            rhiDesc.arrayLayers = arraySize;
            rhiDesc.format = RhiFormat::R32Typeless;
            rhiDesc.usage = RhiTextureUsageFlags::ShaderResource | RhiTextureUsageFlags::DepthStencil;
            rhiDesc.memoryUsage = RhiMemoryUsage::GpuOnly;
            rhiDesc.initialState = RhiResourceState::ShaderResource;
            m_shadowMapHandle = m_device->CreateRhiTexture(rhiDesc);
            m_shadowMapCompat = m_device->GetD3D12CompatibilityResource(m_shadowMapHandle);
        }

        CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        HRESULT hr = S_OK;
        if (!m_shadowMapCompat) {
            if (m_shadowMapHandle.IsValid()) {
                m_device->DestroyRhiResource(m_shadowMapHandle);
                m_shadowMapHandle = {};
            }
            hr = m_device->CreateCommittedResource(&heap,
                                                       D3D12_HEAP_FLAG_NONE,
                                                       &smDesc,
                                                       // RHI 経由生成パス(RhiResourceState::ShaderResource)は常に
                                                       // PIXEL_SHADER_RESOURCE|NON_PIXEL_SHADER_RESOURCE の結合状態を
                                                       // 生成時状態とするため、フォールバックパスもこれに合わせて
                                                       // 初期状態を統一する(LightSystemShadow.cpp 側の最初の
                                                       // バリアの StateBefore 前提と一致させるため)。
                                                       static_cast<D3D12_RESOURCE_STATES>(
                                                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE |
                                                           D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE),
                                                       &clear,
                                                       m_shadowMap);
            if (FAILED(hr)) {
                DebugLogDialog("ShadowMapManager::EnsureShadowResources: Shadow map resource creation failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
                return false;
            }
        }

        Resource* shadowMap = GetShadowMapResource();
        if (!shadowMap || !shadowMap->IsValid()) {
            DebugLogDialog("ShadowMapManager::EnsureShadowResources: Shadow map compatibility resource lookup failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            m_shadowMap.Reset();
            if (m_shadowMapHandle.IsValid()) {
                m_device->DestroyRhiResource(m_shadowMapHandle);
            }
            m_shadowMapHandle = {};
            m_shadowMapCompat = nullptr;
            return false;
        }

        // --- DSV（Depth Stencil View）ヒープを作成 ---
        D3D12_DESCRIPTOR_HEAP_DESC dsvDesc = MakeDsvHeapDesc(kDirectionalCascadeCount); // DSV はシェーダーから直接参照しない
        hr = m_device->CreateDescriptorHeap(dsvDesc, m_dsvHeapShadow);
        if (FAILED(hr)) {
            m_shadowMap.Reset();
            if (m_shadowMapHandle.IsValid()) {
                m_device->DestroyRhiResource(m_shadowMapHandle);
            }
            m_shadowMapHandle = {};
            m_shadowMapCompat = nullptr;
            DebugLogDialog("ShadowMapManager::EnsureShadowResources: Shadow DSV heap creation failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }

        // DSV（深度書き込み用ビュー）を作成
        D3D12_DEPTH_STENCIL_VIEW_DESC dsv = {};
        dsv.Format = DXGI_FORMAT_D32_FLOAT;
        dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
        dsv.Flags = D3D12_DSV_FLAG_NONE;
        dsv.Texture2DArray.ArraySize = 1;
        const UINT dsvInc = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        auto dsvHandle = m_dsvHeapShadow->GetCPUDescriptorHandleForHeapStart();
        // アトラスでは 4 つとも同じスライス 0 を指す (描く範囲はビューポートとシザーで分ける)
        for (uint32_t cascadeIndex = 0; cascadeIndex < kDirectionalCascadeCount; ++cascadeIndex) {
            dsv.Texture2DArray.FirstArraySlice = m_cascadeRects[cascadeIndex].slice;
            m_device->CreateDepthStencilView(*shadowMap, &dsv, dsvHandle);
            dsvHandle.ptr += dsvInc;
        }

        // SRV（ライティングシェーダー読み取り用ビュー）を作成・登録
        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Format = DXGI_FORMAT_R32_FLOAT; // R チャンネルで深度値を読む
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        srvDesc.Texture2DArray.MipLevels = 1;
        srvDesc.Texture2DArray.ArraySize = arraySize;
        srvDesc.Texture2DArray.FirstArraySlice = 0;
        m_device->CreateShaderResourceView(*shadowMap, &srvDesc, m_shadowSrvCpu);

        char message[192];
        std::snprintf(message, sizeof(message),
                      "ShadowMapManager: directional shadow %s %ux%u x%u slice(s), %.0f MiB.\n",
                      layout == DirectionalShadowLayout::Atlas ? "atlas" : "array",
                      m_shadowTextureWidth, m_shadowTextureHeight, arraySize,
                      static_cast<double>(GetShadowTextureBytes()) / (1024.0 * 1024.0));
        DebugLog(message);
        return true;
    }

    CpuDescriptorHandle ShadowMapManager::GetDirectionalCascadeDsv(uint32_t cascadeIndex) const
    {
        CpuDescriptorHandle handle = m_dsvHeapShadow->GetCPUDescriptorHandleForHeapStart();
        if (!m_device) {
            return handle;
        }
        const UINT inc = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
        handle.ptr += static_cast<SIZE_T>(inc) * static_cast<SIZE_T>(cascadeIndex);
        return handle;
    }

    // =========================================================================
    // EnsureLocalShadowAtlas
    // Spot / point shadow atlas (LocalShadowAtlas::kAtlasSize^2 D16, one DSV), created on first use.
    // LightSystem packs the tiles; both the spot (t12) and point SRV slots view this texture as a
    // one-slice Texture2DArray, so the shader declarations stay as they were.
    // =========================================================================
    bool ShadowMapManager::EnsureLocalShadowAtlas()
    {
        if (!m_device) {
            return false;
        }
        if (m_localShadowAtlasReady) {
            return true;
        }
        if (m_localShadowAtlasFailed) {
            return false;
        }
        // Every failure below returns false; clearing this is the last step of the success path.
        m_localShadowAtlasFailed = true;

        ScopedPerfTimer perfTimer("ShadowMapManager::EnsureLocalShadowAtlas");

        // R16_TYPELESS: DSV は D16_UNORM、SRV は R16_UNORM として使う
        D3D12_RESOURCE_DESC smDesc = {};
        smDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        smDesc.Width  = kLocalShadowAtlasSize;
        smDesc.Height = kLocalShadowAtlasSize;
        smDesc.DepthOrArraySize = 1;
        smDesc.MipLevels = 1;
        smDesc.Format = DXGI_FORMAT_R16_TYPELESS;
        smDesc.SampleDesc.Count = 1;
        smDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        smDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;

        D3D12_CLEAR_VALUE clear = {};
        clear.Format = DXGI_FORMAT_D16_UNORM;
        clear.DepthStencil.Depth = 0.0f; // Reverse-Z: far plane clears to 0.0, near plane is 1.0

        CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        HRESULT hr = S_OK;
        m_localShadowAtlasHandle = {};
        m_localShadowAtlasCompat = nullptr;
        if (m_device->GetCapabilities().supportsRhiResourceCreation) {
            RhiTextureDesc rhiDesc{};
            rhiDesc.dimension = RhiResourceDimension::Texture2D;
            rhiDesc.extent = { kLocalShadowAtlasSize, kLocalShadowAtlasSize, 1u };
            rhiDesc.mipLevels = 1u;
            rhiDesc.arrayLayers = 1u;
            rhiDesc.format = RhiFormat::R16Typeless;
            rhiDesc.usage = RhiTextureUsageFlags::ShaderResource | RhiTextureUsageFlags::DepthStencil;
            rhiDesc.memoryUsage = RhiMemoryUsage::GpuOnly;
            rhiDesc.initialState = RhiResourceState::ShaderResource;
            m_localShadowAtlasHandle = m_device->CreateRhiTexture(rhiDesc);
            m_localShadowAtlasCompat = m_device->GetD3D12CompatibilityResource(m_localShadowAtlasHandle);
        }
        if (!m_localShadowAtlasCompat) {
            if (m_localShadowAtlasHandle.IsValid()) {
                m_device->DestroyRhiResource(m_localShadowAtlasHandle);
                m_localShadowAtlasHandle = {};
            }
            hr = m_device->CreateCommittedResource(&heap,
                                                   D3D12_HEAP_FLAG_NONE,
                                                   &smDesc,
                                                   // Same combined read state as the RHI path (ShaderResource) and
                                                   // the first barrier in ExecuteLocalLightShadowPasses (kShadowReadState).
                                                   D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                                                   &clear,
                                                   m_localShadowAtlas);
            if (FAILED(hr)) {
                DebugLogDialog("ShadowMapManager::EnsureLocalShadowAtlas: texture creation failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
                return false;
            }
        }

        Resource* atlas = GetLocalShadowAtlasResource();
        auto releaseAtlas = [&]() {
            m_localShadowAtlas.Reset();
            if (m_localShadowAtlasHandle.IsValid()) {
                m_device->DestroyRhiResource(m_localShadowAtlasHandle);
            }
            m_localShadowAtlasHandle = {};
            m_localShadowAtlasCompat = nullptr;
        };
        if (!atlas || !atlas->IsValid()) {
            DebugLogDialog("ShadowMapManager::EnsureLocalShadowAtlas: texture compatibility resource lookup failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            releaseAtlas();
            return false;
        }

        hr = m_device->CreateDescriptorHeap(MakeDsvHeapDesc(1), m_localShadowAtlasDsvHeap);
        if (FAILED(hr)) {
            releaseAtlas();
            DebugLogDialog("ShadowMapManager::EnsureLocalShadowAtlas: DSV heap creation failed.\n", L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            return false;
        }

        D3D12_DEPTH_STENCIL_VIEW_DESC dsv = {};
        dsv.Format = DXGI_FORMAT_D16_UNORM;
        dsv.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
        dsv.Flags = D3D12_DSV_FLAG_NONE;
        m_device->CreateDepthStencilView(*atlas, &dsv, m_localShadowAtlasDsvHeap->GetCPUDescriptorHandleForHeapStart());

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Format = DXGI_FORMAT_R16_UNORM;
        srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        srvDesc.Texture2DArray.MipLevels = 1;
        srvDesc.Texture2DArray.ArraySize = 1;
        srvDesc.Texture2DArray.FirstArraySlice = 0;
        m_device->CreateShaderResourceView(*atlas, &srvDesc, m_spotShadowSrvCpu);
        m_device->CreateShaderResourceView(*atlas, &srvDesc, m_pointShadowSrvCpu);

        m_localShadowAtlasReady = true;
        m_localShadowAtlasFailed = false;
        return true;
    }

    CpuDescriptorHandle ShadowMapManager::GetLocalShadowAtlasDsv() const
    {
        return m_localShadowAtlasDsvHeap->GetCPUDescriptorHandleForHeapStart();
    }

    // =========================================================================
    // EnsureVsmResources
    // VSM シャドウマップテクスチャ・RTV・ブラー用ディスクリプタヒープを初回生成する。
    // =========================================================================
    bool ShadowMapManager::EnsureVsmResources()
    {
        if (!m_device) return false;
        if (m_vsmResourcesReady) return true;

        ScopedPerfTimer perfTimer("ShadowMapManager::EnsureVsmResources");
        ID3D12Device* dev = m_device->GetDevice();
        if (!dev) return false;

        // --- vsmMap: R16G16B16A16_UNORM (2 層の LVSM モーメント), 4 スライス, RTV + UAV 可 ---
        D3D12_RESOURCE_DESC vsmDesc = {};
        vsmDesc.Dimension        = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        vsmDesc.Width            = m_shadowMapSize;
        vsmDesc.Height           = m_shadowMapSize;
        vsmDesc.DepthOrArraySize = static_cast<UINT16>(kDirectionalCascadeCount);
        vsmDesc.MipLevels        = 1;
        vsmDesc.Format           = DXGI_FORMAT_R16G16B16A16_UNORM;
        vsmDesc.SampleDesc.Count = 1;
        vsmDesc.Layout           = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        vsmDesc.Flags            = D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET |
                                   D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        D3D12_CLEAR_VALUE vsmClear = {};
        vsmClear.Format     = DXGI_FORMAT_R16G16B16A16_UNORM;
        // Matches the VSM pass clear (0 = reverse-Z far plane in every layer).
        vsmClear.Color[0]   = 0.0f;
        vsmClear.Color[1]   = 0.0f;
        vsmClear.Color[2]   = 0.0f;
        vsmClear.Color[3]   = 0.0f;

        CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
        HRESULT hr = S_OK;
        m_vsmMapHandle = {};
        m_vsmMapCompat = nullptr;
        if (m_device->GetCapabilities().supportsRhiResourceCreation) {
            RhiTextureDesc rhiDesc{};
            rhiDesc.dimension = RhiResourceDimension::Texture2D;
            rhiDesc.extent = { m_shadowMapSize, m_shadowMapSize, 1u };
            rhiDesc.mipLevels = 1u;
            rhiDesc.arrayLayers = kDirectionalCascadeCount;
            rhiDesc.format = RhiFormat::R16G16B16A16UNorm;
            rhiDesc.usage = RhiTextureUsageFlags::ShaderResource |
                            RhiTextureUsageFlags::RenderTarget |
                            RhiTextureUsageFlags::UnorderedAccess;
            rhiDesc.memoryUsage = RhiMemoryUsage::GpuOnly;
            rhiDesc.initialState = RhiResourceState::ShaderResource;
            m_vsmMapHandle = m_device->CreateRhiTexture(rhiDesc);
            m_vsmMapCompat = m_device->GetD3D12CompatibilityResource(m_vsmMapHandle);
        }
        if (!m_vsmMapCompat) {
            if (m_vsmMapHandle.IsValid()) {
                m_device->DestroyRhiResource(m_vsmMapHandle);
                m_vsmMapHandle = {};
            }
            hr = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &vsmDesc,
                D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, &vsmClear, m_vsmMap);
            if (FAILED(hr)) {
                DebugLogDialog("ShadowMapManager::EnsureVsmResources: vsmMap creation failed.\n",
                               L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
                return false;
            }
        }

        // --- vsmMapTemp: 同フォーマット, UAV のみ (ブラーのピンポンバッファ) ---
        D3D12_RESOURCE_DESC vsmTempDesc = vsmDesc;
        vsmTempDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        m_vsmMapTempHandle = {};
        m_vsmMapTempCompat = nullptr;
        if (m_device->GetCapabilities().supportsRhiResourceCreation) {
            RhiTextureDesc rhiTempDesc{};
            rhiTempDesc.dimension = RhiResourceDimension::Texture2D;
            rhiTempDesc.extent = { m_shadowMapSize, m_shadowMapSize, 1u };
            rhiTempDesc.mipLevels = 1u;
            rhiTempDesc.arrayLayers = kDirectionalCascadeCount;
            rhiTempDesc.format = RhiFormat::R16G16B16A16UNorm;
            rhiTempDesc.usage = RhiTextureUsageFlags::ShaderResource |
                                RhiTextureUsageFlags::UnorderedAccess;
            rhiTempDesc.memoryUsage = RhiMemoryUsage::GpuOnly;
            rhiTempDesc.initialState = RhiResourceState::UnorderedAccess;
            m_vsmMapTempHandle = m_device->CreateRhiTexture(rhiTempDesc);
            m_vsmMapTempCompat = m_device->GetD3D12CompatibilityResource(m_vsmMapTempHandle);
        }
        if (!m_vsmMapTempCompat) {
            if (m_vsmMapTempHandle.IsValid()) {
                m_device->DestroyRhiResource(m_vsmMapTempHandle);
                m_vsmMapTempHandle = {};
            }
            hr = m_device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &vsmTempDesc,
                D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, m_vsmMapTemp);
            if (FAILED(hr)) {
                DebugLogDialog("ShadowMapManager::EnsureVsmResources: vsmMapTemp creation failed.\n",
                               L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
                m_vsmMap.Reset();
                m_vsmMapTemp.Reset();
                if (m_vsmMapHandle.IsValid()) {
                    m_device->DestroyRhiResource(m_vsmMapHandle);
                }
                if (m_vsmMapTempHandle.IsValid()) {
                    m_device->DestroyRhiResource(m_vsmMapTempHandle);
                }
                m_vsmMapHandle = {}; m_vsmMapTempHandle = {};
                m_vsmMapCompat = nullptr; m_vsmMapTempCompat = nullptr;
                return false;
            }
        }

        // --- RTV ヒープ (kDirectionalCascadeCount 個) ---
        D3D12_DESCRIPTOR_HEAP_DESC rtvHeapDesc = {};
        rtvHeapDesc.NumDescriptors = kDirectionalCascadeCount;
        rtvHeapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        rtvHeapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        hr = m_device->CreateDescriptorHeap(rtvHeapDesc, m_vsmRtvHeap);
        if (FAILED(hr)) {
            DebugLogDialog("ShadowMapManager::EnsureVsmResources: RTV heap creation failed.\n",
                           L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            m_vsmMap.Reset(); m_vsmMapTemp.Reset();
            if (m_vsmMapHandle.IsValid()) {
                m_device->DestroyRhiResource(m_vsmMapHandle);
            }
            if (m_vsmMapTempHandle.IsValid()) {
                m_device->DestroyRhiResource(m_vsmMapTempHandle);
            }
            m_vsmMapHandle = {}; m_vsmMapTempHandle = {};
            m_vsmMapCompat = nullptr; m_vsmMapTempCompat = nullptr;
            return false;
        }

        D3D12_RENDER_TARGET_VIEW_DESC rtvDesc = {};
        rtvDesc.Format                     = DXGI_FORMAT_R16G16B16A16_UNORM;
        rtvDesc.ViewDimension              = D3D12_RTV_DIMENSION_TEXTURE2DARRAY;
        rtvDesc.Texture2DArray.MipSlice    = 0;
        rtvDesc.Texture2DArray.ArraySize   = 1;
        const UINT rtvInc = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        CpuDescriptorHandle rtvHandle = m_vsmRtvHeap->GetCPUDescriptorHandleForHeapStart();
        Resource* vsmMap = GetVsmMapResource();
        Resource* vsmMapTemp = GetVsmMapTempResource();
        if (!vsmMap || !vsmMap->IsValid() || !vsmMapTemp || !vsmMapTemp->IsValid()) {
            DebugLogDialog("ShadowMapManager::EnsureVsmResources: VSM compatibility resource lookup failed.\n",
                           L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            m_vsmMap.Reset(); m_vsmMapTemp.Reset(); m_vsmRtvHeap = {};
            if (m_vsmMapHandle.IsValid()) {
                m_device->DestroyRhiResource(m_vsmMapHandle);
            }
            if (m_vsmMapTempHandle.IsValid()) {
                m_device->DestroyRhiResource(m_vsmMapTempHandle);
            }
            m_vsmMapHandle = {}; m_vsmMapTempHandle = {};
            m_vsmMapCompat = nullptr; m_vsmMapTempCompat = nullptr;
            return false;
        }
        for (uint32_t ci = 0; ci < kDirectionalCascadeCount; ++ci) {
            rtvDesc.Texture2DArray.FirstArraySlice = ci;
            m_device->CreateRenderTargetView(*vsmMap, &rtvDesc, rtvHandle);
            rtvHandle.ptr += rtvInc;
        }

        // --- ブラー用シェーダー可視ディスクリプタヒープ (4 スロット) ---
        // [0] SRV vsmMap    (H-pass 入力)
        // [1] UAV vsmMapTemp (H-pass 出力)
        // [2] SRV vsmMapTemp (V-pass 入力)
        // [3] UAV vsmMap    (V-pass 出力)
        D3D12_DESCRIPTOR_HEAP_DESC blurHeapDesc = {};
        blurHeapDesc.NumDescriptors = 4;
        blurHeapDesc.Type           = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        blurHeapDesc.Flags          = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        hr = m_device->CreateDescriptorHeap(blurHeapDesc, m_vsmBlurDescHeap);
        if (FAILED(hr)) {
            DebugLogDialog("ShadowMapManager::EnsureVsmResources: blur descriptor heap creation failed.\n",
                           L"Sasami Engine Initialize Error", MB_OK | MB_ICONERROR);
            m_vsmMap.Reset(); m_vsmMapTemp.Reset(); m_vsmRtvHeap = {};
            if (m_vsmMapHandle.IsValid()) {
                m_device->DestroyRhiResource(m_vsmMapHandle);
            }
            if (m_vsmMapTempHandle.IsValid()) {
                m_device->DestroyRhiResource(m_vsmMapTempHandle);
            }
            m_vsmMapHandle = {}; m_vsmMapTempHandle = {};
            m_vsmMapCompat = nullptr; m_vsmMapTempCompat = nullptr;
            return false;
        }

        const UINT srvUavInc = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        CpuDescriptorHandle blurCpu = m_vsmBlurDescHeap->GetCPUDescriptorHandleForHeapStart();

        D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Shader4ComponentMapping         = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srvDesc.Format                          = DXGI_FORMAT_R16G16B16A16_UNORM;
        srvDesc.ViewDimension                   = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
        srvDesc.Texture2DArray.MipLevels        = 1;
        srvDesc.Texture2DArray.ArraySize        = kDirectionalCascadeCount;

        D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc = {};
        uavDesc.Format                            = DXGI_FORMAT_R16G16B16A16_UNORM;
        uavDesc.ViewDimension                     = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
        uavDesc.Texture2DArray.ArraySize          = kDirectionalCascadeCount;

        // slot 0: SRV of vsmMap
        m_device->CreateShaderResourceView(*vsmMap, &srvDesc, blurCpu);
        blurCpu.ptr += srvUavInc;

        // slot 1: UAV of vsmMapTemp
        dev->CreateUnorderedAccessView(vsmMapTemp->Get(), nullptr, &uavDesc, blurCpu);
        blurCpu.ptr += srvUavInc;

        // slot 2: SRV of vsmMapTemp
        m_device->CreateShaderResourceView(*vsmMapTemp, &srvDesc, blurCpu);
        blurCpu.ptr += srvUavInc;

        // slot 3: UAV of vsmMap
        dev->CreateUnorderedAccessView(vsmMap->Get(), nullptr, &uavDesc, blurCpu);

        // --- メイン SRV (t13 ライティングパス用) ---
        m_device->CreateShaderResourceView(*vsmMap, &srvDesc, m_vsmSrvCpu);

        m_vsmResourcesReady = true;
        return true;
    }

    CpuDescriptorHandle ShadowMapManager::GetVsmRtv(uint32_t cascadeIndex) const
    {
        CpuDescriptorHandle handle = m_vsmRtvHeap->GetCPUDescriptorHandleForHeapStart();
        if (!m_device) return handle;
        const UINT inc = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        handle.ptr += static_cast<SIZE_T>(inc) * static_cast<SIZE_T>(cascadeIndex);
        return handle;
    }
}
