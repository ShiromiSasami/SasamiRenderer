#include "Renderer/Clouds/CloudNoiseTextures.h"

#include "Renderer/Resources/SrvDescriptorAllocator.h"
#include "Foundation/Math/MathUtil.h"
#include "Foundation/Tools/DebugOutput.h"

#include <chrono>
#include <vector>

namespace SasamiEngine::Render::Clouds
{
    namespace
    {
        constexpr UINT kTableSize = 3;

        D3D12_CPU_DESCRIPTOR_HANDLE Offset(CpuDescriptorHandle base, UINT index, UINT increment)
        {
            D3D12_CPU_DESCRIPTOR_HANDLE h = base;
            h.ptr += static_cast<SIZE_T>(index) * increment;
            return h;
        }

        std::vector<uint16_t> ToHalf(const std::vector<float>& src)
        {
            std::vector<uint16_t> out(src.size());
            for (size_t i = 0; i < src.size(); ++i) {
                out[i] = Math::FloatToHalf(src[i]);
            }
            return out;
        }
    }

    CloudNoiseTextures::~CloudNoiseTextures()
    {
        // Never leave the bake thread running past the owner.
        if (m_bake.valid()) {
            m_bake.wait();
        }
    }

    bool CloudNoiseTextures::Initialize(IRHIDevice& device, SrvDescriptorAllocator& allocator)
    {
        if (m_device != nullptr) {
            return true;
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12 || device.GetDevice() == nullptr) {
            return false;
        }
        if (!allocator.Allocate(kTableSize, m_tableCpu, m_tableGpu)) {
            DebugLog("CloudNoiseTextures::Initialize: SRV allocation failed.\n");
            return false;
        }
        m_device = &device;
        m_increment = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        WriteNullViews();
        return true;
    }

    void CloudNoiseTextures::WriteNullViews()
    {
        ID3D12Device* native = m_device->GetDevice();
        D3D12_SHADER_RESOURCE_VIEW_DESC volume{};
        volume.Format = DXGI_FORMAT_R16_FLOAT;
        volume.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
        volume.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        volume.Texture3D.MipLevels = 1;
        native->CreateShaderResourceView(nullptr, &volume, Offset(m_tableCpu, 0, m_increment));
        native->CreateShaderResourceView(nullptr, &volume, Offset(m_tableCpu, 1, m_increment));

        D3D12_SHADER_RESOURCE_VIEW_DESC weather{};
        weather.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        weather.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        weather.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        weather.Texture2D.MipLevels = 1;
        native->CreateShaderResourceView(nullptr, &weather, Offset(m_tableCpu, 2, m_increment));
    }

    void CloudNoiseTextures::Tick(bool wanted)
    {
        if (m_device == nullptr || m_ready || m_failed) {
            return;
        }
        if (!m_baking) {
            if (!wanted) {
                return;
            }
            m_baking = true;
            m_bake = std::async(std::launch::async, []() { return BakeCloudNoise(CloudNoiseBakeSettings{}); });
            return;
        }
        if (m_bake.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return;
        }
        const CloudNoiseVolumes volumes = m_bake.get();
        m_baking = false;
        m_bakeMs = volumes.bakeMs;
        if (!Upload(volumes)) {
            m_failed = true;
            DebugLog(("CloudNoiseTextures: " + m_lastError + "\n").c_str());
            return;
        }
        m_ready = true;
        DebugLog(("CloudNoiseTextures: baked in " + std::to_string(m_bakeMs) + " ms, uploaded in " +
                  std::to_string(m_uploadMs) + " ms.\n").c_str());
    }

    bool CloudNoiseTextures::Upload(const CloudNoiseVolumes& volumes)
    {
        const auto start = std::chrono::steady_clock::now();
        const std::vector<uint16_t> shape = ToHalf(volumes.shape);
        const std::vector<uint16_t> detail = ToHalf(volumes.detail);
        const uint32_t s = volumes.shapeSize;
        const uint32_t d = volumes.detailSize;
        const uint32_t w = volumes.weatherSize;
        // Each upload ends in a full GPU wait, so the null views written at Initialize are no
        // longer referenced by any in-flight frame when they are replaced below.
        m_shape = m_device->CreateRhiTexture3DFromData(s, s, s, shape.data(), s * 2u, s * s * 2u, RhiFormat::R16Float);
        m_detail = m_device->CreateRhiTexture3DFromData(d, d, d, detail.data(), d * 2u, d * d * 2u, RhiFormat::R16Float);
        const void* weatherMip[1] = { volumes.weather.data() };
        const uint32_t weatherPitch[1] = { w * 4u };
        m_weather = m_device->CreateRhiTexture2DFromData(w, w, 1, weatherMip, weatherPitch, RhiFormat::R8G8B8A8UNorm);
        if (!m_shape.IsValid() || !m_detail.IsValid() || !m_weather.IsValid()) {
            m_lastError = "texture upload failed";
            return false;
        }

        RhiTextureViewDesc volumeView{};
        volumeView.format = RhiFormat::R16Float;
        volumeView.dimension = RhiTextureViewDimension::Texture3D;
        volumeView.mipLevelCount = 1;
        volumeView.arrayLayerCount = 1;
        RhiTextureViewDesc weatherView{};
        weatherView.format = RhiFormat::R8G8B8A8UNorm;
        weatherView.dimension = RhiTextureViewDimension::Texture2D;
        weatherView.mipLevelCount = 1;
        weatherView.arrayLayerCount = 1;
        const bool ok = m_device->CreateRhiShaderResourceView(m_shape, volumeView, { Offset(m_tableCpu, 0, m_increment).ptr }) &&
                        m_device->CreateRhiShaderResourceView(m_detail, volumeView, { Offset(m_tableCpu, 1, m_increment).ptr }) &&
                        m_device->CreateRhiShaderResourceView(m_weather, weatherView, { Offset(m_tableCpu, 2, m_increment).ptr });
        if (!ok) {
            WriteNullViews();
            m_lastError = "SRV creation failed";
            return false;
        }
        m_shapeSize = s;
        m_detailSize = d;
        m_weatherSize = w;
        m_uploadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return true;
    }
}
