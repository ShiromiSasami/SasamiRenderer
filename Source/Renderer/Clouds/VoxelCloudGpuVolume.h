#pragma once

#include "Renderer/Clouds/VoxelCloudField.h"
#include "Renderer/Clouds/VoxelCloudMarcher.h"
#include "Renderer/RHI/RhiDevice.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::Renderer::Clouds
{
    // Mirrors VoxelCloudCB in Shaders/Effects/Volumetric/Cloud/VoxelCloud_March.hlsli. `ray` is the PS's inverse
    // view-projection or the CS's camera rows; params[0..10] are u_camera .. u_grid. The PS pushes it through
    // PushCameraCB: mvp = ray, world = params[0..3], extra0..6 = params[4..10].
    struct VoxelCloudGpuConstants
    {
        float ray[16];
        float params[11][4];
    };
    static_assert(sizeof(VoxelCloudGpuConstants) == 240, "VoxelCloudGpuConstants must match VoxelCloudCB");

    // Fills params from the CPU reference's settings (the same clamps as MarchRay); `ray` is left to the caller.
    VoxelCloudGpuConstants BuildVoxelCloudGpuConstants(const VoxelCloudRenderSettings& settings,
                                                       const Voxel::VoxelGridDesc& desc, float noFeatureDistance,
                                                       const float cameraWorld[3]);

    // GPU copy of VoxelCloudFields + VoxelCloudNoise as seven 3D textures, the t0..t6 of VoxelCloud_March.hlsli:
    // SDF R32F (voxel units), density R16F, type R16F, and the RGBA noise as four R16F textures (one per channel:
    // CreateRhiTexture3DFromData takes one channel only, and four single-channel reads cost the same texel fetches
    // as one RGBA read). Upload ends in a full GPU wait (CreateRhiTexture3DFromData), so the textures it replaces
    // are no longer in use.
    class VoxelCloudGpuVolume
    {
    public:
        static constexpr uint32_t TEXTURE_COUNT = 7;

        bool Upload(IRhiDevice& device, const VoxelCloudFields& fields, const VoxelCloudNoise& noise,
                    std::string& outError);
        void Release();
        bool HasData() const { return m_device != nullptr; }

        // Writes the seven SRVs to consecutive descriptors starting at `first`.
        bool WriteViews(RhiCpuDescriptorHandle first, uint32_t increment) const;

        const Voxel::VoxelGridDesc& Desc() const { return m_desc; }
        float NoFeatureDistance() const { return m_noFeatureDistance; }

    private:
        IRhiDevice* m_device = nullptr;
        RhiTextureHandle m_textures[TEXTURE_COUNT]{};
        Voxel::VoxelGridDesc m_desc{};
        float m_noFeatureDistance = 0.0f;
    };
}

namespace SasamiEngine { using namespace Renderer; }
