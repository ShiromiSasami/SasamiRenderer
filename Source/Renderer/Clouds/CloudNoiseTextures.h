#pragma once

#include "Renderer/Clouds/CloudNoiseBaker.h"
#include "Renderer/RHI/GraphicsDevice.h"

#include <future>
#include <string>

namespace SasamiEngine::inline Renderer
{
    namespace Resources { class SrvDescriptorAllocator; }
    using Resources::SrvDescriptorAllocator;
}

namespace SasamiEngine::inline Renderer::Clouds
{
    // GPU side of the cloud noise: one descriptor table of three SRVs in the renderer's main
    // heap (t0 shape 3D R16F, t1 detail 3D R16F, t2 weather 2D RGBA8). The table is filled with
    // null SRVs at Initialize so the cloud PS can always bind it; Tick starts the CPU bake on a
    // background thread the first time it is asked for and, once the bake is done, uploads the
    // textures and rewrites the table. DX12-only (native descriptor writes and
    // CreateRhiTexture2DFromData), like the cloud pass's own root signature.
    class CloudNoiseTextures
    {
    public:
        CloudNoiseTextures() = default;
        ~CloudNoiseTextures();
        CloudNoiseTextures(const CloudNoiseTextures&) = delete;
        CloudNoiseTextures& operator=(const CloudNoiseTextures&) = delete;

        bool Initialize(IRHIDevice& device, SrvDescriptorAllocator& allocator);
        bool IsInitialized() const { return m_device != nullptr; }

        // Call once per frame before recording. `wanted` starts the bake if it has not run yet.
        void Tick(bool wanted);

        bool IsReady() const { return m_ready; }
        bool IsBaking() const { return m_baking; }
        GpuDescriptorHandle GetTable() const { return m_tableGpu; }
        const std::string& GetLastError() const { return m_lastError; }
        double GetBakeMs() const { return m_bakeMs; }
        double GetUploadMs() const { return m_uploadMs; }
        uint32_t GetShapeSize() const { return m_shapeSize; }
        uint32_t GetDetailSize() const { return m_detailSize; }
        uint32_t GetWeatherSize() const { return m_weatherSize; }

    private:
        void WriteNullViews();
        bool Upload(const CloudNoiseVolumes& volumes);

        IRHIDevice* m_device = nullptr;
        CpuDescriptorHandle m_tableCpu{};
        GpuDescriptorHandle m_tableGpu{};
        UINT m_increment = 0;

        std::future<CloudNoiseVolumes> m_bake;
        bool m_baking = false;
        bool m_ready = false;
        bool m_failed = false;
        std::string m_lastError;
        double m_bakeMs = 0.0;
        double m_uploadMs = 0.0;
        uint32_t m_shapeSize = 0;
        uint32_t m_detailSize = 0;
        uint32_t m_weatherSize = 0;

        RhiTextureHandle m_shape{};
        RhiTextureHandle m_detail{};
        RhiTextureHandle m_weather{};
    };
}
