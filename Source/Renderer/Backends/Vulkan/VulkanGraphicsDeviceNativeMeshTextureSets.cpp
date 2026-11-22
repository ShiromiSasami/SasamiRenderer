// VulkanGraphicsDeviceNativeMeshTextureSets.cpp
// Texture descriptor set layout, pool and the per-material texture sets of the static native mesh path.
#include "Renderer/Backends/Vulkan/VulkanGraphicsDevice.h"
#include "Renderer/Backends/Vulkan/VulkanGraphicsDeviceUtils.h"

#if RHI_VULKAN

#include "Foundation/Tools/DebugOutput.h"

#include <array>
#include <cstdint>

namespace SasamiEngine::Render
{
    // Called from EnsureNativeMeshResources after the default textures.
    bool VulkanGraphicsDevice::CreateNativeMeshTextureSetLayout()
    {
        // --- descriptor set layout (t0=binding100 sampled image, s0=binding200 sampler,
        // t1=binding101 sampled ambient cube, s1=binding201 ambient sampler,
        // t2=binding102 sampled occlusion image, s2=binding202 occlusion sampler,
        // t3=binding103 sampled shadow depth, s3=binding203 shadow comparison sampler,
        // t4=binding104 sampled runtime-AO image, s4=binding204 runtime-AO sampler) ---
        {
            VkDescriptorSetLayoutBinding bindings[10]{};
            bindings[0].binding         = 100;
            bindings[0].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            bindings[0].descriptorCount = 1;
            bindings[0].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            bindings[1].binding         = 200;
            bindings[1].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            bindings[1].descriptorCount = 1;
            bindings[1].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            bindings[2].binding         = 101;
            bindings[2].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            bindings[2].descriptorCount = 1;
            bindings[2].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            bindings[3].binding         = 201;
            bindings[3].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            bindings[3].descriptorCount = 1;
            bindings[3].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            bindings[4].binding         = 102;
            bindings[4].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            bindings[4].descriptorCount = 1;
            bindings[4].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            bindings[5].binding         = 202;
            bindings[5].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            bindings[5].descriptorCount = 1;
            bindings[5].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            bindings[6].binding         = 103;
            bindings[6].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            bindings[6].descriptorCount = 1;
            bindings[6].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            bindings[7].binding         = 203;
            bindings[7].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            bindings[7].descriptorCount = 1;
            bindings[7].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            bindings[8].binding         = 104;
            bindings[8].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            bindings[8].descriptorCount = 1;
            bindings[8].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            bindings[9].binding         = 204;
            bindings[9].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            bindings[9].descriptorCount = 1;
            bindings[9].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;
            VkDescriptorSetLayoutCreateInfo descLayoutInfo{};
            descLayoutInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            descLayoutInfo.bindingCount = static_cast<uint32_t>(std::size(bindings));
            descLayoutInfo.pBindings    = bindings;
            if (vkCreateDescriptorSetLayout(m_device, &descLayoutInfo, nullptr, &m_nativeMeshDescSetLayout) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: descriptor set layout failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
        }

        return true;
    }

    // Last step of EnsureNativeMeshResources: needs the dummies, the shadow map and the AO views.
    bool VulkanGraphicsDevice::CreateNativeMeshTexturePool()
    {
        // --- descriptor pool (1024 sets for unique albedo/ambient-cube/occlusion combinations; each
        // set now consumes five SAMPLED_IMAGE and five SAMPLER descriptors, one pair per binding
        // pair -- the fourth being the shadow depth view/comparison sampler at t3/s3 and the fifth
        // the runtime-AO view/sampler at t4/s4. The counts are 1024 x 5, so they have to grow with
        // every binding pair added or allocation starts failing part-way through a scene. ---
        {
            VkDescriptorPoolSize poolSizes[2]{};
            poolSizes[0].type            = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            poolSizes[0].descriptorCount = 5120;
            poolSizes[1].type            = VK_DESCRIPTOR_TYPE_SAMPLER;
            poolSizes[1].descriptorCount = 5120;
            VkDescriptorPoolCreateInfo poolInfo{};
            poolInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            poolInfo.maxSets       = 1024;
            poolInfo.poolSizeCount = 2;
            poolInfo.pPoolSizes    = poolSizes;
            if (vkCreateDescriptorPool(m_device, &poolInfo, nullptr, &m_nativeMeshDescPool) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: descriptor pool failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
        }

        // Pre-allocate descriptor set for key=(0, 0, 0) (no albedo / no ambient cube / no occlusion
        // -- the dummy fallback for all three binding pairs). The occlusion binding reuses the same
        // 1x1 white dummy as albedo: a white R channel reads as materialAo=1.0, i.e. "fully
        // unoccluded", which is exactly the neutral value needed when there is no AO texture.
        {
            VkDescriptorSetAllocateInfo dummyAlloc{};
            dummyAlloc.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            dummyAlloc.descriptorPool     = m_nativeMeshDescPool;
            dummyAlloc.descriptorSetCount = 1;
            dummyAlloc.pSetLayouts        = &m_nativeMeshDescSetLayout;
            VkDescriptorSet dummySet = VK_NULL_HANDLE;
            if (vkAllocateDescriptorSets(m_device, &dummyAlloc, &dummySet) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy descriptor set alloc failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
            WriteNativeMeshTextureSet(dummySet, m_nativeMeshDummyImageView,
                                      m_nativeMeshDummyAmbientCubeImageView, m_nativeMeshDummyImageView);
            m_nativeMeshDescSets[0][0][0] = dummySet;
        }

        return true;
    }

    // Writes all 10 bindings of one texture set. Albedo / ambient cube / occlusion come from the
    // caller (real views or the dummies); shadow and runtime AO are the same for every set.
    void VulkanGraphicsDevice::WriteNativeMeshTextureSet(VkDescriptorSet set, VkImageView albedoView,
                                                         VkImageView ambientCubeView, VkImageView occlusionView)
    {
        VkDescriptorImageInfo imgInfo{};
        imgInfo.imageView   = albedoView;
        imgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo smpInfo{};
        smpInfo.sampler = m_nativeMeshSampler;
        VkDescriptorImageInfo ambientImgInfo{};
        ambientImgInfo.imageView   = ambientCubeView;
        ambientImgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo ambientSmpInfo{};
        ambientSmpInfo.sampler = m_nativeMeshAmbientCubeSampler;
        VkDescriptorImageInfo occlusionImgInfo{};
        occlusionImgInfo.imageView   = occlusionView;
        occlusionImgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo occlusionSmpInfo{};
        // Same linear/repeat sampler as albedo: the occlusion image shares the albedo's UV set and
        // wrap conventions (it's either the same packed ORM texture or absent).
        occlusionSmpInfo.sampler = m_nativeMeshSampler;
        // Shadow map view/sampler are the same for every texture-set combination (there is only
        // ever one shadow map), so every set just points at VulkanShadowMap's current
        // view/sampler -- always valid, real or dummy (see VulkanShadowMap::ImageView()).
        VkDescriptorImageInfo shadowImgInfo{};
        shadowImgInfo.imageView   = m_nativeShadowMap.ImageView();
        shadowImgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo shadowSmpInfo{};
        shadowSmpInfo.sampler = m_nativeShadowMap.ComparisonSampler();
        // Likewise one runtime-AO texture for the whole frame, bound into every set. Linear-clamp
        // rather than the albedo's linear-repeat: this is a screen-space lookup, so a wrap at the
        // edges would read the opposite side of the frame. Normally always valid, real or
        // white-dummy (see VulkanAmbientOcclusion::AoImageView()), but fall back to this path's own
        // 1x1 white image if even the AO module's fallback failed to build: a null imageView in a
        // descriptor write is undefined behaviour, and the albedo dummy reads 1.0 in R, which is
        // the same no-occlusion value.
        VkDescriptorImageInfo aoImgInfo{};
        aoImgInfo.imageView   = m_nativeAmbientOcclusion.AoImageView() != VK_NULL_HANDLE
            ? m_nativeAmbientOcclusion.AoImageView()
            : m_nativeMeshDummyImageView;
        aoImgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo aoSmpInfo{};
        aoSmpInfo.sampler = m_nativeAmbientOcclusion.AoSampler() != VK_NULL_HANDLE
            ? m_nativeAmbientOcclusion.AoSampler()
            : m_nativeMeshSampler;

        struct BindingInfo
        {
            uint32_t binding;
            VkDescriptorType type;
            const VkDescriptorImageInfo* info;
        };
        const BindingInfo bindings[] = {
            { 100, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &imgInfo },
            { 200, VK_DESCRIPTOR_TYPE_SAMPLER,       &smpInfo },
            { 101, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &ambientImgInfo },
            { 201, VK_DESCRIPTOR_TYPE_SAMPLER,       &ambientSmpInfo },
            { 102, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &occlusionImgInfo },
            { 202, VK_DESCRIPTOR_TYPE_SAMPLER,       &occlusionSmpInfo },
            { 103, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &shadowImgInfo },
            { 203, VK_DESCRIPTOR_TYPE_SAMPLER,       &shadowSmpInfo },
            { 104, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, &aoImgInfo },
            { 204, VK_DESCRIPTOR_TYPE_SAMPLER,       &aoSmpInfo },
        };
        VkWriteDescriptorSet writes[std::size(bindings)]{};
        for (size_t i = 0; i < std::size(bindings); ++i) {
            writes[i].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[i].dstSet          = set;
            writes[i].dstBinding      = bindings[i].binding;
            writes[i].descriptorType  = bindings[i].type;
            writes[i].descriptorCount = 1;
            writes[i].pImageInfo      = bindings[i].info;
        }
        vkUpdateDescriptorSets(m_device, static_cast<uint32_t>(std::size(writes)), writes, 0, nullptr);
    }

    VkDescriptorSet VulkanGraphicsDevice::GetOrCreateNativeMeshTextureDescriptorSet(
        uint64_t albedoSrv, uint64_t ambientCubeSrv, uint64_t occlusionSrv)
    {
        // Resolve each srv to its actual view up front; an unresolved handle (0, or a stale one
        // that failed to look up) folds into the (0, 0, 0) key below, same fallback the
        // single-binding cache always had. occlusionSrv is expected to already be 0 when the caller
        // decided not to bind a real AO texture (occlusionSlotHasAo is false) -- see the call sites
        // in VulkanGraphicsDevice.cpp.
        VkImageView albedoView = VK_NULL_HANDLE;
        if (albedoSrv != 0) {
            auto it = m_rhiImageViews.find(albedoSrv);
            if (it != m_rhiImageViews.end() && it->second != VK_NULL_HANDLE) {
                albedoView = it->second;
            } else {
                albedoSrv = 0;
            }
        }
        VkImageView ambientView = VK_NULL_HANDLE;
        if (ambientCubeSrv != 0) {
            auto it = m_rhiImageViews.find(ambientCubeSrv);
            if (it != m_rhiImageViews.end() && it->second != VK_NULL_HANDLE) {
                ambientView = it->second;
            } else {
                ambientCubeSrv = 0;
            }
        }
        VkImageView occlusionView = VK_NULL_HANDLE;
        if (occlusionSrv != 0) {
            auto it = m_rhiImageViews.find(occlusionSrv);
            if (it != m_rhiImageViews.end() && it->second != VK_NULL_HANDLE) {
                occlusionView = it->second;
            } else {
                occlusionSrv = 0;
            }
        }

        auto& byAmbient = m_nativeMeshDescSets[albedoSrv];
        auto& byOcclusion = byAmbient[ambientCubeSrv];
        auto found = byOcclusion.find(occlusionSrv);
        if (found != byOcclusion.end()) {
            return found->second;
        }
        if (albedoSrv == 0 && ambientCubeSrv == 0 && occlusionSrv == 0) {
            return byOcclusion[0]; // pre-allocated in CreateNativeMeshTexturePool
        }
        if (albedoView == VK_NULL_HANDLE) {
            albedoView = m_nativeMeshDummyImageView;
        }
        if (ambientView == VK_NULL_HANDLE) {
            ambientView = m_nativeMeshDummyAmbientCubeImageView;
        }
        // Same 1x1 white dummy as albedo: an unoccluded material reads materialAo=1.0 from it (see
        // NativeMesh.hlsl), matching "AO texture absent" rendering exactly as before this existed.
        if (occlusionView == VK_NULL_HANDLE) {
            occlusionView = m_nativeMeshDummyImageView;
        }

        VkDescriptorSetAllocateInfo texAlloc{};
        texAlloc.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        texAlloc.descriptorPool     = m_nativeMeshDescPool;
        texAlloc.descriptorSetCount = 1;
        texAlloc.pSetLayouts        = &m_nativeMeshDescSetLayout;
        VkDescriptorSet newSet = VK_NULL_HANDLE;
        if (vkAllocateDescriptorSets(m_device, &texAlloc, &newSet) != VK_SUCCESS) {
            return m_nativeMeshDescSets[0][0][0];
        }

        WriteNativeMeshTextureSet(newSet, albedoView, ambientView, occlusionView);

        byOcclusion[occlusionSrv] = newSet;
        return newSet;
    }
} // namespace SasamiEngine::Render
#endif
