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
            VkDescriptorImageInfo dummyImageInfo{};
            dummyImageInfo.imageView   = m_nativeMeshDummyImageView;
            dummyImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkDescriptorImageInfo dummySamplerInfo{};
            dummySamplerInfo.sampler = m_nativeMeshSampler;
            VkDescriptorImageInfo dummyAmbientImageInfo{};
            dummyAmbientImageInfo.imageView   = m_nativeMeshDummyAmbientCubeImageView;
            dummyAmbientImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkDescriptorImageInfo dummyAmbientSamplerInfo{};
            dummyAmbientSamplerInfo.sampler = m_nativeMeshAmbientCubeSampler;
            // Always valid regardless of whether the real shadow map exists this run -- see
            // VulkanShadowMap::ImageView()/ComparisonSampler().
            VkDescriptorImageInfo dummyShadowImageInfo{};
            dummyShadowImageInfo.imageView   = m_nativeShadowMap.ImageView();
            dummyShadowImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkDescriptorImageInfo dummyShadowSamplerInfo{};
            dummyShadowSamplerInfo.sampler = m_nativeShadowMap.ComparisonSampler();
            // Normally always valid, real or white-dummy (see VulkanAmbientOcclusion::AoImageView()),
            // but fall back to this path's own 1x1 white image if even the AO module's fallback
            // failed to build: a null imageView in a descriptor write is undefined behaviour, and
            // the albedo dummy reads 1.0 in R, which is the same no-occlusion value.
            VkDescriptorImageInfo dummyAoImageInfo{};
            dummyAoImageInfo.imageView   = m_nativeAmbientOcclusion.AoImageView() != VK_NULL_HANDLE
                ? m_nativeAmbientOcclusion.AoImageView()
                : m_nativeMeshDummyImageView;
            dummyAoImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            VkDescriptorImageInfo dummyAoSamplerInfo{};
            dummyAoSamplerInfo.sampler = m_nativeAmbientOcclusion.AoSampler() != VK_NULL_HANDLE
                ? m_nativeAmbientOcclusion.AoSampler()
                : m_nativeMeshSampler;
            VkWriteDescriptorSet writes[10]{};
            writes[0].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[0].dstSet          = dummySet;
            writes[0].dstBinding      = 100;
            writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[0].descriptorCount = 1;
            writes[0].pImageInfo      = &dummyImageInfo;
            writes[1].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[1].dstSet          = dummySet;
            writes[1].dstBinding      = 200;
            writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            writes[1].descriptorCount = 1;
            writes[1].pImageInfo      = &dummySamplerInfo;
            writes[2].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[2].dstSet          = dummySet;
            writes[2].dstBinding      = 101;
            writes[2].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[2].descriptorCount = 1;
            writes[2].pImageInfo      = &dummyAmbientImageInfo;
            writes[3].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[3].dstSet          = dummySet;
            writes[3].dstBinding      = 201;
            writes[3].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            writes[3].descriptorCount = 1;
            writes[3].pImageInfo      = &dummyAmbientSamplerInfo;
            writes[4].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[4].dstSet          = dummySet;
            writes[4].dstBinding      = 102;
            writes[4].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[4].descriptorCount = 1;
            writes[4].pImageInfo      = &dummyImageInfo;
            writes[5].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[5].dstSet          = dummySet;
            writes[5].dstBinding      = 202;
            writes[5].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            writes[5].descriptorCount = 1;
            writes[5].pImageInfo      = &dummySamplerInfo;
            writes[6].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[6].dstSet          = dummySet;
            writes[6].dstBinding      = 103;
            writes[6].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[6].descriptorCount = 1;
            writes[6].pImageInfo      = &dummyShadowImageInfo;
            writes[7].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[7].dstSet          = dummySet;
            writes[7].dstBinding      = 203;
            writes[7].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            writes[7].descriptorCount = 1;
            writes[7].pImageInfo      = &dummyShadowSamplerInfo;
            writes[8].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[8].dstSet          = dummySet;
            writes[8].dstBinding      = 104;
            writes[8].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes[8].descriptorCount = 1;
            writes[8].pImageInfo      = &dummyAoImageInfo;
            writes[9].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[9].dstSet          = dummySet;
            writes[9].dstBinding      = 204;
            writes[9].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
            writes[9].descriptorCount = 1;
            writes[9].pImageInfo      = &dummyAoSamplerInfo;
            vkUpdateDescriptorSets(m_device, static_cast<uint32_t>(std::size(writes)), writes, 0, nullptr);
            m_nativeMeshDescSets[0][0][0] = dummySet;
        }

        return true;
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

        VkDescriptorImageInfo imgInfo{};
        imgInfo.imageView   = albedoView;
        imgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo smpInfo{};
        smpInfo.sampler = m_nativeMeshSampler;
        VkDescriptorImageInfo ambientImgInfo{};
        ambientImgInfo.imageView   = ambientView;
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
        // ever one shadow map), so every newly created set just points at VulkanShadowMap's
        // current view/sampler -- always valid, real or dummy (see ImageView()'s comment).
        VkDescriptorImageInfo shadowImgInfo{};
        shadowImgInfo.imageView   = m_nativeShadowMap.ImageView();
        shadowImgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo shadowSmpInfo{};
        shadowSmpInfo.sampler = m_nativeShadowMap.ComparisonSampler();
        // Likewise one runtime-AO texture for the whole frame, bound into every set. Linear-clamp
        // rather than the albedo's linear-repeat: this is a screen-space lookup, so a wrap at the
        // edges would read the opposite side of the frame.
        VkDescriptorImageInfo aoImgInfo{};
        aoImgInfo.imageView   = m_nativeAmbientOcclusion.AoImageView() != VK_NULL_HANDLE
            ? m_nativeAmbientOcclusion.AoImageView()
            : m_nativeMeshDummyImageView;
        aoImgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        VkDescriptorImageInfo aoSmpInfo{};
        aoSmpInfo.sampler = m_nativeAmbientOcclusion.AoSampler() != VK_NULL_HANDLE
            ? m_nativeAmbientOcclusion.AoSampler()
            : m_nativeMeshSampler;

        VkWriteDescriptorSet writes[10]{};
        writes[0].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet          = newSet;
        writes[0].dstBinding      = 100;
        writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[0].descriptorCount = 1;
        writes[0].pImageInfo      = &imgInfo;
        writes[1].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet          = newSet;
        writes[1].dstBinding      = 200;
        writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[1].descriptorCount = 1;
        writes[1].pImageInfo      = &smpInfo;
        writes[2].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[2].dstSet          = newSet;
        writes[2].dstBinding      = 101;
        writes[2].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[2].descriptorCount = 1;
        writes[2].pImageInfo      = &ambientImgInfo;
        writes[3].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[3].dstSet          = newSet;
        writes[3].dstBinding      = 201;
        writes[3].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[3].descriptorCount = 1;
        writes[3].pImageInfo      = &ambientSmpInfo;
        writes[4].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[4].dstSet          = newSet;
        writes[4].dstBinding      = 102;
        writes[4].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[4].descriptorCount = 1;
        writes[4].pImageInfo      = &occlusionImgInfo;
        writes[5].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[5].dstSet          = newSet;
        writes[5].dstBinding      = 202;
        writes[5].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[5].descriptorCount = 1;
        writes[5].pImageInfo      = &occlusionSmpInfo;
        writes[6].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[6].dstSet          = newSet;
        writes[6].dstBinding      = 103;
        writes[6].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[6].descriptorCount = 1;
        writes[6].pImageInfo      = &shadowImgInfo;
        writes[7].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[7].dstSet          = newSet;
        writes[7].dstBinding      = 203;
        writes[7].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[7].descriptorCount = 1;
        writes[7].pImageInfo      = &shadowSmpInfo;
        writes[8].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[8].dstSet          = newSet;
        writes[8].dstBinding      = 104;
        writes[8].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        writes[8].descriptorCount = 1;
        writes[8].pImageInfo      = &aoImgInfo;
        writes[9].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[9].dstSet          = newSet;
        writes[9].dstBinding      = 204;
        writes[9].descriptorType  = VK_DESCRIPTOR_TYPE_SAMPLER;
        writes[9].descriptorCount = 1;
        writes[9].pImageInfo      = &aoSmpInfo;
        vkUpdateDescriptorSets(m_device, static_cast<uint32_t>(std::size(writes)), writes, 0, nullptr);

        byOcclusion[occlusionSrv] = newSet;
        return newSet;
    }
} // namespace SasamiEngine::Render
#endif
