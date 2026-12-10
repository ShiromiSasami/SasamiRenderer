#include "Renderer/Clouds/VoxelCloudGpuVolume.h"

import Sasami.Common;

#include <algorithm>
#include <cmath>
#include <vector>

namespace SasamiEngine::inline Renderer::Clouds
{
    namespace
    {
        std::vector<uint16_t> ToHalves(const float* values, size_t count, size_t stride)
        {
            std::vector<uint16_t> halves(count);
            for (size_t i = 0; i < count; ++i) {
                halves[i] = Math::FloatToHalf(values[i * stride]);
            }
            return halves;
        }
    }

    VoxelCloudGpuConstants BuildVoxelCloudGpuConstants(const VoxelCloudRenderSettings& settings,
                                                       const Voxel::VoxelGridDesc& desc, float noFeatureDistance,
                                                       const float cameraWorld[3])
    {
        VoxelCloudGpuConstants c{};
        const float voxelSize = desc.voxelSize > 0.0f ? desc.voxelSize : 1.0f;
        float sunDir[3] = { settings.sunDirection[0], settings.sunDirection[1], settings.sunDirection[2] };
        const float sunLength = std::sqrt(sunDir[0] * sunDir[0] + sunDir[1] * sunDir[1] + sunDir[2] * sunDir[2]);
        if (sunLength > 0.0f) {
            for (float& v : sunDir) {
                v /= sunLength;
            }
        }
        const VoxelCloudShapeSettings& shape = settings.shape;
        const float ambient = settings.ambientIntensity;
        float (&p)[11][4] = c.params;
        for (int i = 0; i < 3; ++i) {
            p[0][i] = (cameraWorld[i] - desc.origin[i]) / voxelSize;
        }
        p[0][3] = std::max(settings.step, 0.05f);
        p[1][0] = static_cast<float>(desc.dimX);
        p[1][1] = static_cast<float>(desc.dimY);
        p[1][2] = static_cast<float>(desc.dimZ);
        p[1][3] = noFeatureDistance;
        p[2][0] = ProfileOutset(shape);
        p[2][1] = 1.0f / std::max(shape.profileDepth, 1.0e-3f);
        p[2][2] = 1.0f / std::max(shape.noiseTile, 1.0e-3f);
        p[2][3] = shape.typeOverride;
        p[3][0] = shape.densityScale;
        p[3][1] = settings.extinction;
        p[3][2] = settings.albedo;
        p[3][3] = settings.skip ? settings.skipScale : 0.0f;
        for (int i = 0; i < 3; ++i) {
            p[4][i] = sunDir[i];
            p[5][i] = settings.sunColor[i] * settings.sunIntensity;
            p[6][i] = settings.ambientTop[i] * ambient;
            p[7][i] = settings.ambientBottom[i] * ambient;
            p[10][i] = desc.origin[i];
        }
        p[4][3] = settings.powder;
        p[5][3] = settings.phaseForwardWeight;
        p[6][3] = settings.phaseForwardG;
        p[7][3] = settings.phaseBackG;
        p[8][0] = static_cast<float>(std::min(std::max(settings.scatterOctaves, 1u), 8u));
        p[8][1] = settings.octaveExtinction;
        p[8][2] = settings.octaveContribution;
        p[8][3] = settings.octaveEccentricity;
        p[9][0] = static_cast<float>(settings.lightSteps);
        p[9][1] = std::max(settings.lightStep0, 0.05f);
        p[10][3] = voxelSize;
        return c;
    }

    bool VoxelCloudGpuVolume::Upload(IRhiDevice& device, const VoxelCloudFields& fields, const VoxelCloudNoise& noise,
                                     std::string& outError)
    {
        Release();
        if (fields.Empty() || noise.size == 0
            || noise.texels.size() != static_cast<size_t>(noise.size) * noise.size * noise.size * 4) {
            outError = "VoxelCloudGpuVolume: no fields or noise to upload";
            return false;
        }
        const uint32_t dimX = fields.sdf.DimX();
        const uint32_t dimY = fields.sdf.DimY();
        const uint32_t dimZ = fields.sdf.DimZ();
        const size_t voxelCount = static_cast<size_t>(dimX) * dimY * dimZ;
        if (fields.density.size() != voxelCount || fields.type.size() != voxelCount) {
            outError = "VoxelCloudGpuVolume: density / type do not match the SDF grid";
            return false;
        }

        const std::vector<uint16_t> density = ToHalves(fields.density.data(), voxelCount, 1);
        const std::vector<uint16_t> type = ToHalves(fields.type.data(), voxelCount, 1);
        m_textures[0] = device.CreateRhiTexture3DFromData(dimX, dimY, dimZ, fields.sdf.Values().data(),
                                                          dimX * 4, dimX * dimY * 4, RhiFormat::R32Float);
        m_textures[1] = device.CreateRhiTexture3DFromData(dimX, dimY, dimZ, density.data(), dimX * 2,
                                                          dimX * dimY * 2, RhiFormat::R16Float);
        m_textures[2] = device.CreateRhiTexture3DFromData(dimX, dimY, dimZ, type.data(), dimX * 2,
                                                          dimX * dimY * 2, RhiFormat::R16Float);
        const uint32_t n = noise.size;
        const size_t noiseCount = static_cast<size_t>(n) * n * n;
        for (uint32_t channel = 0; channel < 4; ++channel) {
            const std::vector<uint16_t> halves = ToHalves(noise.texels.data() + channel, noiseCount, 4);
            m_textures[3 + channel] =
                device.CreateRhiTexture3DFromData(n, n, n, halves.data(), n * 2, n * n * 2, RhiFormat::R16Float);
        }
        m_device = &device;
        for (const RhiTextureHandle& texture : m_textures) {
            if (!texture.IsValid()) {
                Release();
                outError = "VoxelCloudGpuVolume: failed to create a 3D texture (D3D12 / Vulkan only)";
                return false;
            }
        }
        m_desc = fields.desc;
        m_noFeatureDistance = fields.sdf.NoFeatureDistance();
        return true;
    }

    void VoxelCloudGpuVolume::Release()
    {
        if (m_device == nullptr) {
            return;
        }
        // Frames in flight may still read these textures.
        m_device->WaitForRhiIdle();
        for (RhiTextureHandle& texture : m_textures) {
            if (texture.IsValid()) {
                m_device->DestroyRhiResource(texture);
            }
            texture = {};
        }
        m_device = nullptr;
    }

    bool VoxelCloudGpuVolume::WriteViews(RhiCpuDescriptorHandle first, uint32_t increment) const
    {
        if (m_device == nullptr) {
            return false;
        }
        for (uint32_t i = 0; i < TEXTURE_COUNT; ++i) {
            RhiTextureViewDesc view{};
            view.format = i == 0 ? RhiFormat::R32Float : RhiFormat::R16Float;
            view.dimension = RhiTextureViewDimension::Texture3D;
            view.mipLevelCount = 1;
            if (!m_device->CreateRhiShaderResourceView(m_textures[i], view,
                                                       { first.ptr + static_cast<uint64_t>(i) * increment })) {
                return false;
            }
        }
        return true;
    }
}
