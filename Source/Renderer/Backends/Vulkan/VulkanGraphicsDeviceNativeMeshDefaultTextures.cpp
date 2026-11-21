// VulkanGraphicsDeviceNativeMeshDefaultTextures.cpp
// Samplers and the 1x1 white dummy texture / ambient cube of the static native mesh path.
#include "Renderer/Backends/Vulkan/VulkanGraphicsDevice.h"
#include "Renderer/Backends/Vulkan/VulkanGraphicsDeviceUtils.h"

#if RHI_VULKAN

#include "Foundation/Tools/DebugOutput.h"

#include <cstdint>
#include <cstring>

namespace SasamiEngine::Render
{
    // Called from EnsureNativeMeshResources right after the render pass.
    bool VulkanGraphicsDevice::CreateNativeMeshDefaultTextures()
    {
        // --- default linear-repeat sampler ---
        {
            VkSamplerCreateInfo samplerInfo{};
            samplerInfo.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            samplerInfo.magFilter    = VK_FILTER_LINEAR;
            samplerInfo.minFilter    = VK_FILTER_LINEAR;
            samplerInfo.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_LINEAR;
            samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
            samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
            samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
            samplerInfo.maxLod       = VK_LOD_CLAMP_NONE;
            if (vkCreateSampler(m_device, &samplerInfo, nullptr, &m_nativeMeshSampler) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: sampler creation failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
        }

        // --- ambient-cube sampler (clamp to edge, single mip -- same convention as the sky's
        // m_nativeSkyCubeSampler; a repeat-wrap 2D sampler would seam a cube's face edges) ---
        {
            VkSamplerCreateInfo samplerInfo{};
            samplerInfo.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            samplerInfo.magFilter    = VK_FILTER_LINEAR;
            samplerInfo.minFilter    = VK_FILTER_LINEAR;
            samplerInfo.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_LINEAR;
            samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            samplerInfo.maxLod       = 0.0f;
            if (vkCreateSampler(m_device, &samplerInfo, nullptr, &m_nativeMeshAmbientCubeSampler) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: ambient cube sampler creation failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
        }

        // --- 1×1 white dummy texture (fallback when no albedo SRV is provided) ---
        {
            constexpr uint32_t w = 1, h = 1;
            const uint8_t whitePixel[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
            const VkDeviceSize uploadSize = 4;

            VkImageCreateInfo dummyImageInfo{};
            dummyImageInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            dummyImageInfo.imageType     = VK_IMAGE_TYPE_2D;
            dummyImageInfo.format        = VK_FORMAT_R8G8B8A8_UNORM;
            dummyImageInfo.extent        = { w, h, 1u };
            dummyImageInfo.mipLevels     = 1;
            dummyImageInfo.arrayLayers   = 1;
            dummyImageInfo.samples       = VK_SAMPLE_COUNT_1_BIT;
            dummyImageInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
            dummyImageInfo.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            dummyImageInfo.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
            dummyImageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (vkCreateImage(m_device, &dummyImageInfo, nullptr, &m_nativeMeshDummyImage) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy image create failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkMemoryRequirements dummyReqs{};
            vkGetImageMemoryRequirements(m_device, m_nativeMeshDummyImage, &dummyReqs);
            VkMemoryAllocateInfo dummyAllocInfo{};
            dummyAllocInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            dummyAllocInfo.allocationSize  = dummyReqs.size;
            dummyAllocInfo.memoryTypeIndex = FindMemoryType(dummyReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (dummyAllocInfo.memoryTypeIndex == UINT32_MAX ||
                vkAllocateMemory(m_device, &dummyAllocInfo, nullptr, &m_nativeMeshDummyMemory) != VK_SUCCESS ||
                vkBindImageMemory(m_device, m_nativeMeshDummyImage, m_nativeMeshDummyMemory, 0) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy image memory failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            // Upload via staging buffer
            VkBuffer stagingBuf = VK_NULL_HANDLE;
            VkDeviceMemory stagingMem = VK_NULL_HANDLE;
            VkBufferCreateInfo stagingBufInfo{};
            stagingBufInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            stagingBufInfo.size        = uploadSize;
            stagingBufInfo.usage       = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            stagingBufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            if (vkCreateBuffer(m_device, &stagingBufInfo, nullptr, &stagingBuf) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy staging buffer failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
            VkMemoryRequirements stagingReqs{};
            vkGetBufferMemoryRequirements(m_device, stagingBuf, &stagingReqs);
            VkMemoryAllocateInfo stagingAllocInfo{};
            stagingAllocInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            stagingAllocInfo.allocationSize  = stagingReqs.size;
            stagingAllocInfo.memoryTypeIndex = FindMemoryType(stagingReqs.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            bool stagingOk =
                stagingAllocInfo.memoryTypeIndex != UINT32_MAX &&
                vkAllocateMemory(m_device, &stagingAllocInfo, nullptr, &stagingMem) == VK_SUCCESS &&
                vkBindBufferMemory(m_device, stagingBuf, stagingMem, 0) == VK_SUCCESS;
            if (stagingOk) {
                void* mapped = nullptr;
                stagingOk = vkMapMemory(m_device, stagingMem, 0, uploadSize, 0, &mapped) == VK_SUCCESS && mapped;
                if (stagingOk) {
                    std::memcpy(mapped, whitePixel, 4);
                    vkUnmapMemory(m_device, stagingMem);
                }
            }
            if (stagingOk) {
                VkCommandBuffer uploadCmd = VK_NULL_HANDLE;
                VkCommandBufferAllocateInfo uploadAllocInfo{};
                uploadAllocInfo.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
                uploadAllocInfo.commandPool        = m_commandPool;
                uploadAllocInfo.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
                uploadAllocInfo.commandBufferCount = 1;
                stagingOk = vkAllocateCommandBuffers(m_device, &uploadAllocInfo, &uploadCmd) == VK_SUCCESS;
                if (stagingOk) {
                    VkCommandBufferBeginInfo uploadBegin{};
                    uploadBegin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
                    uploadBegin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                    stagingOk = vkBeginCommandBuffer(uploadCmd, &uploadBegin) == VK_SUCCESS;
                    if (stagingOk) {
                        VkImageMemoryBarrier toTransfer{};
                        toTransfer.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                        toTransfer.dstAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
                        toTransfer.oldLayout           = VK_IMAGE_LAYOUT_UNDEFINED;
                        toTransfer.newLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        toTransfer.image               = m_nativeMeshDummyImage;
                        toTransfer.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                        vkCmdPipelineBarrier(uploadCmd,
                            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            0, 0, nullptr, 0, nullptr, 1, &toTransfer);

                        VkBufferImageCopy copyRegion{};
                        copyRegion.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
                        copyRegion.imageExtent      = { w, h, 1u };
                        vkCmdCopyBufferToImage(uploadCmd, stagingBuf, m_nativeMeshDummyImage,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

                        VkImageMemoryBarrier toRead{};
                        toRead.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                        toRead.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
                        toRead.dstAccessMask       = VK_ACCESS_SHADER_READ_BIT;
                        toRead.oldLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                        toRead.newLayout           = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                        toRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        toRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        toRead.image               = m_nativeMeshDummyImage;
                        toRead.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
                        vkCmdPipelineBarrier(uploadCmd,
                            VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                            0, 0, nullptr, 0, nullptr, 1, &toRead);

                        stagingOk = vkEndCommandBuffer(uploadCmd) == VK_SUCCESS;
                    }
                    if (stagingOk) {
                        VkSubmitInfo uploadSubmit{};
                        uploadSubmit.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
                        uploadSubmit.commandBufferCount = 1;
                        uploadSubmit.pCommandBuffers    = &uploadCmd;
                        stagingOk =
                            vkQueueSubmit(m_graphicsQueue, 1, &uploadSubmit, VK_NULL_HANDLE) == VK_SUCCESS &&
                            vkQueueWaitIdle(m_graphicsQueue) == VK_SUCCESS;
                    }
                    vkFreeCommandBuffers(m_device, m_commandPool, 1, &uploadCmd);
                }
            }
            if (stagingMem != VK_NULL_HANDLE) vkFreeMemory(m_device, stagingMem, nullptr);
            if (stagingBuf != VK_NULL_HANDLE) vkDestroyBuffer(m_device, stagingBuf, nullptr);
            if (!stagingOk) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy texture upload failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkImageViewCreateInfo dummyViewInfo{};
            dummyViewInfo.sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            dummyViewInfo.image            = m_nativeMeshDummyImage;
            dummyViewInfo.viewType         = VK_IMAGE_VIEW_TYPE_2D;
            dummyViewInfo.format           = VK_FORMAT_R8G8B8A8_UNORM;
            dummyViewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            if (vkCreateImageView(m_device, &dummyViewInfo, nullptr, &m_nativeMeshDummyImageView) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy image view failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
        }

        // --- 1x1x6 white dummy ambient cube (bound when desc.ambientCubeSrv is 0 or unresolved;
        // same shape as the sky's dummy cube in VulkanGraphicsDeviceSky.cpp) ---
        {
            constexpr uint32_t w = 1, h = 1, faceCount = 6;
            const uint8_t whitePixel[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
            const VkDeviceSize uploadSize = 4 * faceCount;

            VkImageCreateInfo dummyCubeImageInfo{};
            dummyCubeImageInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            dummyCubeImageInfo.flags         = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
            dummyCubeImageInfo.imageType     = VK_IMAGE_TYPE_2D;
            dummyCubeImageInfo.format        = VK_FORMAT_R8G8B8A8_UNORM;
            dummyCubeImageInfo.extent        = { w, h, 1u };
            dummyCubeImageInfo.mipLevels     = 1;
            dummyCubeImageInfo.arrayLayers   = faceCount;
            dummyCubeImageInfo.samples       = VK_SAMPLE_COUNT_1_BIT;
            dummyCubeImageInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
            dummyCubeImageInfo.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            dummyCubeImageInfo.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
            dummyCubeImageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (vkCreateImage(m_device, &dummyCubeImageInfo, nullptr, &m_nativeMeshDummyAmbientCubeImage) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy ambient cube image create failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkMemoryRequirements dummyCubeReqs{};
            vkGetImageMemoryRequirements(m_device, m_nativeMeshDummyAmbientCubeImage, &dummyCubeReqs);
            VkMemoryAllocateInfo dummyCubeAllocInfo{};
            dummyCubeAllocInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            dummyCubeAllocInfo.allocationSize  = dummyCubeReqs.size;
            dummyCubeAllocInfo.memoryTypeIndex = FindMemoryType(dummyCubeReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (dummyCubeAllocInfo.memoryTypeIndex == UINT32_MAX ||
                vkAllocateMemory(m_device, &dummyCubeAllocInfo, nullptr, &m_nativeMeshDummyAmbientCubeMemory) != VK_SUCCESS ||
                vkBindImageMemory(m_device, m_nativeMeshDummyAmbientCubeImage, m_nativeMeshDummyAmbientCubeMemory, 0) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy ambient cube image memory failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            // Upload via staging buffer: the same 4-byte pixel repeated once per face.
            VkBuffer stagingBuf = VK_NULL_HANDLE;
            VkDeviceMemory stagingMem = VK_NULL_HANDLE;
            VkBufferCreateInfo stagingBufInfo{};
            stagingBufInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            stagingBufInfo.size        = uploadSize;
            stagingBufInfo.usage       = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            stagingBufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            if (vkCreateBuffer(m_device, &stagingBufInfo, nullptr, &stagingBuf) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy ambient cube staging buffer failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
            VkMemoryRequirements stagingReqs{};
            vkGetBufferMemoryRequirements(m_device, stagingBuf, &stagingReqs);
            VkMemoryAllocateInfo stagingAllocInfo{};
            stagingAllocInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            stagingAllocInfo.allocationSize  = stagingReqs.size;
            stagingAllocInfo.memoryTypeIndex = FindMemoryType(stagingReqs.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            bool stagingOk =
                stagingAllocInfo.memoryTypeIndex != UINT32_MAX &&
                vkAllocateMemory(m_device, &stagingAllocInfo, nullptr, &stagingMem) == VK_SUCCESS &&
                vkBindBufferMemory(m_device, stagingBuf, stagingMem, 0) == VK_SUCCESS;
            if (stagingOk) {
                void* mapped = nullptr;
                stagingOk = vkMapMemory(m_device, stagingMem, 0, uploadSize, 0, &mapped) == VK_SUCCESS && mapped;
                if (stagingOk) {
                    uint8_t* dst = static_cast<uint8_t*>(mapped);
                    for (uint32_t face = 0; face < faceCount; ++face) {
                        std::memcpy(dst + face * 4, whitePixel, 4);
                    }
                    vkUnmapMemory(m_device, stagingMem);
                }
            }
            if (stagingOk) {
                VkCommandBuffer uploadCmd = VK_NULL_HANDLE;
                VkCommandBufferAllocateInfo uploadAllocInfo{};
                uploadAllocInfo.sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
                uploadAllocInfo.commandPool        = m_commandPool;
                uploadAllocInfo.level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
                uploadAllocInfo.commandBufferCount = 1;
                stagingOk = vkAllocateCommandBuffers(m_device, &uploadAllocInfo, &uploadCmd) == VK_SUCCESS;
                if (stagingOk) {
                    VkCommandBufferBeginInfo uploadBegin{};
                    uploadBegin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
                    uploadBegin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
                    stagingOk = vkBeginCommandBuffer(uploadCmd, &uploadBegin) == VK_SUCCESS;
                    if (stagingOk) {
                        VkImageMemoryBarrier toTransfer{};
                        toTransfer.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                        toTransfer.dstAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
                        toTransfer.oldLayout           = VK_IMAGE_LAYOUT_UNDEFINED;
                        toTransfer.newLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                        toTransfer.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        toTransfer.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        toTransfer.image               = m_nativeMeshDummyAmbientCubeImage;
                        toTransfer.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, faceCount };
                        vkCmdPipelineBarrier(uploadCmd,
                            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                            0, 0, nullptr, 0, nullptr, 1, &toTransfer);

                        VkBufferImageCopy copyRegion{};
                        copyRegion.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, faceCount };
                        copyRegion.imageExtent      = { w, h, 1u };
                        vkCmdCopyBufferToImage(uploadCmd, stagingBuf, m_nativeMeshDummyAmbientCubeImage,
                            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

                        VkImageMemoryBarrier toRead{};
                        toRead.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                        toRead.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
                        toRead.dstAccessMask       = VK_ACCESS_SHADER_READ_BIT;
                        toRead.oldLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                        toRead.newLayout           = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                        toRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        toRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                        toRead.image               = m_nativeMeshDummyAmbientCubeImage;
                        toRead.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, faceCount };
                        vkCmdPipelineBarrier(uploadCmd,
                            VK_PIPELINE_STAGE_TRANSFER_BIT,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                            0, 0, nullptr, 0, nullptr, 1, &toRead);

                        stagingOk = vkEndCommandBuffer(uploadCmd) == VK_SUCCESS;
                    }
                    if (stagingOk) {
                        VkSubmitInfo uploadSubmit{};
                        uploadSubmit.sType              = VK_STRUCTURE_TYPE_SUBMIT_INFO;
                        uploadSubmit.commandBufferCount = 1;
                        uploadSubmit.pCommandBuffers    = &uploadCmd;
                        stagingOk =
                            vkQueueSubmit(m_graphicsQueue, 1, &uploadSubmit, VK_NULL_HANDLE) == VK_SUCCESS &&
                            vkQueueWaitIdle(m_graphicsQueue) == VK_SUCCESS;
                    }
                    vkFreeCommandBuffers(m_device, m_commandPool, 1, &uploadCmd);
                }
            }
            if (stagingMem != VK_NULL_HANDLE) vkFreeMemory(m_device, stagingMem, nullptr);
            if (stagingBuf != VK_NULL_HANDLE) vkDestroyBuffer(m_device, stagingBuf, nullptr);
            if (!stagingOk) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy ambient cube upload failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkImageViewCreateInfo dummyCubeViewInfo{};
            dummyCubeViewInfo.sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            dummyCubeViewInfo.image            = m_nativeMeshDummyAmbientCubeImage;
            dummyCubeViewInfo.viewType         = VK_IMAGE_VIEW_TYPE_CUBE;
            dummyCubeViewInfo.format           = VK_FORMAT_R8G8B8A8_UNORM;
            dummyCubeViewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, faceCount };
            if (vkCreateImageView(m_device, &dummyCubeViewInfo, nullptr, &m_nativeMeshDummyAmbientCubeImageView) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: dummy ambient cube image view failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
        }

        return true;
    }
} // namespace SasamiEngine::Render
#endif
