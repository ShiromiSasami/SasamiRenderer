#pragma once
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Scene/LocalShadowAtlas.h"
#include <functional>

namespace SasamiEngine::inline Renderer::Scene
{
    class ShadowMapManager
    {
    public:
        static constexpr uint32_t kDirectionalCascadeCount = 4u;
        static constexpr uint32_t kPointShadowFaceCount = 6u;
        // Spot / point shadow atlas edge; equals LocalShadowAtlas::kAtlasSize (task 20261204-local-shadow-atlas).
        static constexpr uint32_t kLocalShadowAtlasSize = LocalShadowAtlas::kAtlasSize;

        // How the directional cascades are stored (task 20260829-todo144, `render.shadowatlas`).
        // Array: one Texture2DArray, every cascade m_shadowMapSize^2 in its own slice (256 MiB).
        // Atlas: one Texture2D, cascades 0-1 at m_shadowMapSize^2 and 2-3 at half that, packed by
        // ComputeCascadeRects into 4096x10240 (160 MiB). Shaders read both through a
        // Texture2DArray SRV; LightCB shadowCascadeAtlasRect/Info map a cascade's UV into it.
        enum class DirectionalShadowLayout : uint8_t { Array, Atlas };

        // Where one cascade lives in the shadow texture, in texels.
        struct CascadeRect
        {
            uint32_t x = 0;
            uint32_t y = 0;
            uint32_t size = 0;
            uint32_t slice = 0;
        };

        using AllocateSrvRangeCallback = std::function<bool(UINT count,
                                                            CpuDescriptorHandle& outCpu,
                                                            GpuDescriptorHandle& outGpu)>;

        ~ShadowMapManager();

        bool Initialize(IRHIDevice& device, const AllocateSrvRangeCallback& allocateSrvRange);

        // Creates the cascade texture in `layout`. A live texture in the other layout is released
        // after WaitForGPU (frames in flight still read it) and rebuilt.
        bool EnsureShadowResources(DirectionalShadowLayout layout);
        bool EnsureLocalShadowAtlas();
        bool IsLocalShadowAtlasFailed() const { return m_localShadowAtlasFailed; }
        bool EnsureVsmResources();

        GpuDescriptorHandle GetShadowSrv()      const { return m_shadowSrv; }
        // Both view the local shadow atlas (the lighting passes bind them to separate tables).
        GpuDescriptorHandle GetSpotShadowSrv()  const { return m_spotShadowSrv; }
        GpuDescriptorHandle GetPointShadowSrv() const { return m_pointShadowSrv; }
        GpuDescriptorHandle GetVsmSrv()         const { return m_vsmSrv; }

        CpuDescriptorHandle GetDirectionalCascadeDsv(uint32_t cascadeIndex) const;
        CpuDescriptorHandle GetVsmRtv(uint32_t cascadeIndex) const;
        CpuDescriptorHandle GetLocalShadowAtlasDsv() const;

        // Size of cascade 0 (and of every cascade and VSM slice in the array layout).
        UINT GetShadowMapSize()      const { return m_shadowMapSize; }
        // Layout of the texture that currently exists (Array before the first Ensure).
        DirectionalShadowLayout GetShadowLayout() const { return m_shadowLayout; }
        const CascadeRect& GetCascadeRect(uint32_t cascadeIndex) const;
        Viewport GetCascadeViewport(uint32_t cascadeIndex) const;
        Rect     GetCascadeScissor(uint32_t cascadeIndex) const;
        UINT GetShadowTextureWidth()  const { return m_shadowTextureWidth; }
        UINT GetShadowTextureHeight() const { return m_shadowTextureHeight; }
        uint64_t GetShadowTextureBytes() const;

        // Places the cascades for `layout` (shelf packing in cascade order, rows as wide as the
        // largest cascade) and returns the texture extent. Pure; checked by `render.shadowatlas`.
        static void ComputeCascadeRects(DirectionalShadowLayout layout,
                                        uint32_t baseSize,
                                        CascadeRect (&outRects)[kDirectionalCascadeCount],
                                        uint32_t& outWidth,
                                        uint32_t& outHeight);

        // Raw resource access (needed by LightSystem::ExecuteShadowPass for barriers)
        Resource& GetShadowMap()      { return *GetShadowMapResource(); }
        Resource& GetLocalShadowAtlas() { return *GetLocalShadowAtlasResource(); }
        Resource& GetVsmMap()        { return *GetVsmMapResource(); }
        Resource& GetVsmMapTemp()    { return *GetVsmMapTempResource(); }
        DescriptorHeap& GetVsmBlurDescHeap() { return m_vsmBlurDescHeap; }

    private:
        Resource* GetShadowMapResource() const;
        Resource* GetLocalShadowAtlasResource() const;
        Resource* GetVsmMapResource() const;
        Resource* GetVsmMapTempResource() const;
        void ReleaseShadowMap();

        IRHIDevice* m_device = nullptr;

        Resource m_shadowMap;
        RhiTextureHandle m_shadowMapHandle{};
        Resource* m_shadowMapCompat = nullptr;
        DescriptorHeap m_dsvHeapShadow;
        CpuDescriptorHandle m_shadowSrvCpu{};
        GpuDescriptorHandle m_shadowSrv{};
        UINT m_shadowMapSize = 4096;
        DirectionalShadowLayout m_shadowLayout = DirectionalShadowLayout::Array;
        CascadeRect m_cascadeRects[kDirectionalCascadeCount]{};
        UINT m_shadowTextureWidth = 0;
        UINT m_shadowTextureHeight = 0;

        // Spot / point shadow atlas: Texture2D kLocalShadowAtlasSize^2, R16_TYPELESS (D16 DSV, R16 SRV).
        // LightSystem places the tiles (LocalShadowAtlas::Pack); m_spotShadowSrv and m_pointShadowSrv view it.
        Resource m_localShadowAtlas;
        RhiTextureHandle m_localShadowAtlasHandle{};
        Resource* m_localShadowAtlasCompat = nullptr;
        DescriptorHeap m_localShadowAtlasDsvHeap;
        CpuDescriptorHandle m_spotShadowSrvCpu{};
        GpuDescriptorHandle m_spotShadowSrv{};
        CpuDescriptorHandle m_pointShadowSrvCpu{};
        GpuDescriptorHandle m_pointShadowSrv{};
        bool m_localShadowAtlasReady = false;
        // Set when creating the atlas failed once: no retry (and no error dialog) every frame.
        bool m_localShadowAtlasFailed = false;

        Resource m_vsmMap;          // R16G16B16A16_UNORM (two LVSM layers of (d, d^2)), kShadowMapSize x kShadowMapSize, kDirectionalCascadeCount slices
        Resource m_vsmMapTemp;      // same format, ping-pong for blur
        RhiTextureHandle m_vsmMapHandle{};
        RhiTextureHandle m_vsmMapTempHandle{};
        Resource* m_vsmMapCompat = nullptr;
        Resource* m_vsmMapTempCompat = nullptr;
        DescriptorHeap m_vsmRtvHeap;       // RTV heap: kDirectionalCascadeCount RTVs for vsmMap
        DescriptorHeap m_vsmBlurDescHeap;  // shader-visible: 4 slots (SRV+UAV for H-pass, SRV+UAV for V-pass)
        CpuDescriptorHandle m_vsmSrvCpu{};  // CPU handle in main SRV heap (for lighting pass t13)
        GpuDescriptorHandle m_vsmSrv{};     // GPU handle for t13 binding
        bool m_vsmResourcesReady = false;
    };
}

namespace SasamiEngine::inline Renderer { using namespace Scene; }
