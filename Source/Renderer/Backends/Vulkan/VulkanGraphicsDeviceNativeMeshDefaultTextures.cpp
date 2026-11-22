// VulkanGraphicsDeviceNativeMeshDefaultTextures.cpp
// Samplers and the 1x1 white dummy texture / ambient cube of the static native mesh path.
#include "Renderer/Backends/Vulkan/VulkanGraphicsDevice.h"
#include "Renderer/Backends/Vulkan/VulkanGraphicsDeviceUtils.h"

#if RHI_VULKAN

#include "Foundation/Tools/DebugOutput.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace SasamiEngine::Render
{
    // Called from EnsureNativeMeshResources right after the render pass.
    bool VulkanGraphicsDevice::CreateNativeMeshDefaultTextures()
    {
        constexpr const char* kLogPrefix = "VulkanGraphicsDevice::EnsureNativeMeshResources: ";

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
        if (!CreateNativeMeshWhiteDummyImage(kLogPrefix, 1, m_nativeMeshDummyImage, m_nativeMeshDummyMemory,
                                             m_nativeMeshDummyImageView, "dummy")) {
            DestroyNativeMeshResources();
            return false;
        }

        // --- 1x1x6 white dummy ambient cube (bound when desc.ambientCubeSrv is 0 or unresolved;
        // the sky's dummy cube in VulkanGraphicsDeviceSky.cpp is made by the same helper) ---
        if (!CreateNativeMeshWhiteDummyImage(kLogPrefix, 6, m_nativeMeshDummyAmbientCubeImage, m_nativeMeshDummyAmbientCubeMemory,
                                             m_nativeMeshDummyAmbientCubeImageView, "dummy ambient cube")) {
            DestroyNativeMeshResources();
            return false;
        }

        return true;
    }

    // Creates a 1x1 RGBA8 white image with layerCount layers (6 = cube), uploads it through a
    // staging buffer and a one-time command buffer (waits for the queue), and creates its view.
    // Failure lines read "<logPrefix><label><what>". On failure the handles created so far stay
    // in the out parameters; the caller destroys them with its own resource set
    // (DestroyNativeMeshResources / DestroyNativeSkyResources).
    bool VulkanGraphicsDevice::CreateNativeMeshWhiteDummyImage(const char* logPrefix,
                                                               uint32_t layerCount,
                                                               VkImage& image,
                                                               VkDeviceMemory& memory,
                                                               VkImageView& view,
                                                               const char* label)
    {
        constexpr uint32_t w = 1, h = 1;
        const uint8_t whitePixel[4] = { 0xFF, 0xFF, 0xFF, 0xFF };
        const VkDeviceSize uploadSize = 4 * layerCount;
        const bool cube = layerCount == 6;

        auto logFailure = [logPrefix, label](const char* what) {
            std::string message = logPrefix;
            message += label;
            message += what;
            DebugLog(message.c_str());
        };

        // The view is either a single-layer 2D view or a cube; other layer counts have no view type here.
        if (layerCount != 1 && !cube)
        {
            logFailure(" image needs 1 or 6 layers.\n");
            return false;
        }

        VkImageCreateInfo imageInfo{};
        imageInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        imageInfo.flags         = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0u;
        imageInfo.imageType     = VK_IMAGE_TYPE_2D;
        imageInfo.format        = VK_FORMAT_R8G8B8A8_UNORM;
        imageInfo.extent        = { w, h, 1u };
        imageInfo.mipLevels     = 1;
        imageInfo.arrayLayers   = layerCount;
        imageInfo.samples       = VK_SAMPLE_COUNT_1_BIT;
        imageInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
        imageInfo.usage         = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        imageInfo.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
        imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        if (vkCreateImage(m_device, &imageInfo, nullptr, &image) != VK_SUCCESS) {
            logFailure(" image create failed.\n");
            return false;
        }

        VkMemoryRequirements imageReqs{};
        vkGetImageMemoryRequirements(m_device, image, &imageReqs);
        VkMemoryAllocateInfo imageAllocInfo{};
        imageAllocInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        imageAllocInfo.allocationSize  = imageReqs.size;
        imageAllocInfo.memoryTypeIndex = FindMemoryType(imageReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (imageAllocInfo.memoryTypeIndex == UINT32_MAX ||
            vkAllocateMemory(m_device, &imageAllocInfo, nullptr, &memory) != VK_SUCCESS ||
            vkBindImageMemory(m_device, image, memory, 0) != VK_SUCCESS) {
            logFailure(" image memory failed.\n");
            return false;
        }

        // Upload via staging buffer: the same 4-byte pixel repeated once per layer.
        VkBuffer stagingBuf = VK_NULL_HANDLE;
        VkDeviceMemory stagingMem = VK_NULL_HANDLE;
        VkBufferCreateInfo stagingBufInfo{};
        stagingBufInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        stagingBufInfo.size        = uploadSize;
        stagingBufInfo.usage       = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        stagingBufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(m_device, &stagingBufInfo, nullptr, &stagingBuf) != VK_SUCCESS) {
            logFailure(" staging buffer failed.\n");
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
                for (uint32_t layer = 0; layer < layerCount; ++layer) {
                    std::memcpy(dst + layer * 4, whitePixel, 4);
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
                    toTransfer.image               = image;
                    toTransfer.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layerCount };
                    vkCmdPipelineBarrier(uploadCmd,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                        0, 0, nullptr, 0, nullptr, 1, &toTransfer);

                    VkBufferImageCopy copyRegion{};
                    copyRegion.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layerCount };
                    copyRegion.imageExtent      = { w, h, 1u };
                    vkCmdCopyBufferToImage(uploadCmd, stagingBuf, image,
                        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

                    VkImageMemoryBarrier toRead{};
                    toRead.sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                    toRead.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
                    toRead.dstAccessMask       = VK_ACCESS_SHADER_READ_BIT;
                    toRead.oldLayout           = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
                    toRead.newLayout           = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                    toRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    toRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                    toRead.image               = image;
                    toRead.subresourceRange    = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layerCount };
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
            logFailure(cube ? " upload failed.\n" : " texture upload failed.\n");
            return false;
        }

        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType            = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image            = image;
        viewInfo.viewType         = cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format           = VK_FORMAT_R8G8B8A8_UNORM;
        viewInfo.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, layerCount };
        if (vkCreateImageView(m_device, &viewInfo, nullptr, &view) != VK_SUCCESS) {
            logFailure(" image view failed.\n");
            return false;
        }
        return true;
    }
} // namespace SasamiEngine::Render
#endif
