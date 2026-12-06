// VulkanGraphicsDeviceNativeMesh.cpp
// Destroy / Ensure for the static native mesh path. Ensure creates the pieces in order through the
// helpers in VulkanGraphicsDeviceNativeMeshDefaultTextures/Pipelines/TextureSets.cpp.
#include "Renderer/Backends/Vulkan/VulkanGraphicsDevice.h"
#include "Renderer/Backends/Vulkan/VulkanGraphicsDeviceUtils.h"

#if RHI_VULKAN

import Sasami.Common;

#include <cstdint>
#include <vector>

namespace SasamiEngine::Renderer::Backends::Vulkan
{
    void VulkanGraphicsDevice::DestroyNativeMeshResources()
    {
        if (m_device != VK_NULL_HANDLE) {
            if (m_nativeMeshPipeline != VK_NULL_HANDLE) {
                vkDestroyPipeline(m_device, m_nativeMeshPipeline, nullptr);
            }
            if (m_nativeMeshTransparentPipeline != VK_NULL_HANDLE) {
                vkDestroyPipeline(m_device, m_nativeMeshTransparentPipeline, nullptr);
            }
            for (VkPipeline pipeline : m_nativeMeshCullPipelines) {
                if (pipeline != VK_NULL_HANDLE) {
                    vkDestroyPipeline(m_device, pipeline, nullptr);
                }
            }
            if (m_nativeMeshPipelineLayout != VK_NULL_HANDLE) {
                vkDestroyPipelineLayout(m_device, m_nativeMeshPipelineLayout, nullptr);
            }
            // Destroy descriptor pool first (implicitly frees all descriptor sets)
            if (m_nativeMeshDescPool != VK_NULL_HANDLE) {
                vkDestroyDescriptorPool(m_device, m_nativeMeshDescPool, nullptr);
            }
            if (m_nativeMeshDescSetLayout != VK_NULL_HANDLE) {
                vkDestroyDescriptorSetLayout(m_device, m_nativeMeshDescSetLayout, nullptr);
            }
            if (m_nativeMeshSampler != VK_NULL_HANDLE) {
                vkDestroySampler(m_device, m_nativeMeshSampler, nullptr);
            }
            if (m_nativeMeshDummyImageView != VK_NULL_HANDLE) {
                vkDestroyImageView(m_device, m_nativeMeshDummyImageView, nullptr);
            }
            if (m_nativeMeshDummyImage != VK_NULL_HANDLE) {
                vkDestroyImage(m_device, m_nativeMeshDummyImage, nullptr);
            }
            if (m_nativeMeshDummyMemory != VK_NULL_HANDLE) {
                vkFreeMemory(m_device, m_nativeMeshDummyMemory, nullptr);
            }
            if (m_nativeMeshAmbientCubeSampler != VK_NULL_HANDLE) {
                vkDestroySampler(m_device, m_nativeMeshAmbientCubeSampler, nullptr);
            }
            if (m_nativeMeshDummyAmbientCubeImageView != VK_NULL_HANDLE) {
                vkDestroyImageView(m_device, m_nativeMeshDummyAmbientCubeImageView, nullptr);
            }
            if (m_nativeMeshDummyAmbientCubeImage != VK_NULL_HANDLE) {
                vkDestroyImage(m_device, m_nativeMeshDummyAmbientCubeImage, nullptr);
            }
            if (m_nativeMeshDummyAmbientCubeMemory != VK_NULL_HANDLE) {
                vkFreeMemory(m_device, m_nativeMeshDummyAmbientCubeMemory, nullptr);
            }
            for (VkFramebuffer framebuffer : m_nativeMeshFramebuffers) {
                if (framebuffer != VK_NULL_HANDLE) {
                    vkDestroyFramebuffer(m_device, framebuffer, nullptr);
                }
            }
            if (m_nativeMeshRenderPass != VK_NULL_HANDLE) {
                vkDestroyRenderPass(m_device, m_nativeMeshRenderPass, nullptr);
            }
            for (VkImageView view : m_nativeMeshDepthViews) {
                if (view != VK_NULL_HANDLE) {
                    vkDestroyImageView(m_device, view, nullptr);
                }
            }
            for (VkImage image : m_nativeMeshDepthImages) {
                if (image != VK_NULL_HANDLE) {
                    vkDestroyImage(m_device, image, nullptr);
                }
            }
            for (VkDeviceMemory memory : m_nativeMeshDepthMemory) {
                if (memory != VK_NULL_HANDLE) {
                    vkFreeMemory(m_device, memory, nullptr);
                }
            }
            if (m_nativeMeshFrameDescPool != VK_NULL_HANDLE) {
                vkDestroyDescriptorPool(m_device, m_nativeMeshFrameDescPool, nullptr);
            }
            if (m_nativeMeshFrameDescSetLayout != VK_NULL_HANDLE) {
                vkDestroyDescriptorSetLayout(m_device, m_nativeMeshFrameDescSetLayout, nullptr);
            }
            if (m_nativeMeshFrameUboMapped != nullptr && m_nativeMeshFrameUboMemory != VK_NULL_HANDLE) {
                vkUnmapMemory(m_device, m_nativeMeshFrameUboMemory);
            }
            if (m_nativeMeshFrameUbo != VK_NULL_HANDLE) {
                vkDestroyBuffer(m_device, m_nativeMeshFrameUbo, nullptr);
            }
            if (m_nativeMeshFrameUboMemory != VK_NULL_HANDLE) {
                vkFreeMemory(m_device, m_nativeMeshFrameUboMemory, nullptr);
            }
        }

        m_nativeShadowMap.Destroy();
        m_nativeAmbientOcclusion.Destroy();
        m_nativeAmbientOcclusionReadyThisFrame = false;

        m_nativeMeshPipeline         = VK_NULL_HANDLE;
        m_nativeMeshTransparentPipeline = VK_NULL_HANDLE;
        m_nativeMeshCullPipelines[0] = VK_NULL_HANDLE;
        m_nativeMeshCullPipelines[1] = VK_NULL_HANDLE;
        m_nativeMeshPipelineLayout  = VK_NULL_HANDLE;
        m_nativeMeshDescPool         = VK_NULL_HANDLE;
        m_nativeMeshDescSetLayout    = VK_NULL_HANDLE;
        m_nativeMeshSampler          = VK_NULL_HANDLE;
        m_nativeMeshDummyImageView   = VK_NULL_HANDLE;
        m_nativeMeshDummyImage       = VK_NULL_HANDLE;
        m_nativeMeshDummyMemory      = VK_NULL_HANDLE;
        m_nativeMeshAmbientCubeSampler        = VK_NULL_HANDLE;
        m_nativeMeshDummyAmbientCubeImageView = VK_NULL_HANDLE;
        m_nativeMeshDummyAmbientCubeImage     = VK_NULL_HANDLE;
        m_nativeMeshDummyAmbientCubeMemory    = VK_NULL_HANDLE;
        m_nativeMeshDescSets.clear();
        m_nativeMeshRenderPass       = VK_NULL_HANDLE;
        m_nativeMeshFramebuffers.clear();
        m_nativeMeshDepthImages.clear();
        m_nativeMeshDepthMemory.clear();
        m_nativeMeshDepthViews.clear();
        m_nativeMeshFrameDescPool       = VK_NULL_HANDLE;
        m_nativeMeshFrameDescSetLayout  = VK_NULL_HANDLE;
        m_nativeMeshFrameDescSet        = VK_NULL_HANDLE;
        m_nativeMeshFrameUbo            = VK_NULL_HANDLE;
        m_nativeMeshFrameUboMemory      = VK_NULL_HANDLE;
        m_nativeMeshFrameUboMapped      = nullptr;
    }

    bool VulkanGraphicsDevice::EnsureNativeMeshResources()
    {
        if (m_device == VK_NULL_HANDLE || m_swapchainImageViews.empty()) {
            return false;
        }
        if (m_nativeMeshPipeline != VK_NULL_HANDLE &&
            m_nativeMeshTransparentPipeline != VK_NULL_HANDLE &&
            m_nativeMeshCullPipelines[1] != VK_NULL_HANDLE &&
            m_nativeMeshPipelineLayout != VK_NULL_HANDLE &&
            m_nativeMeshRenderPass != VK_NULL_HANDLE &&
            m_nativeMeshFramebuffers.size() == m_swapchainImageViews.size() &&
            m_nativeMeshDepthViews.size() == m_swapchainImageViews.size() &&
            m_nativeMeshFrameDescSet != VK_NULL_HANDLE) {
            return true;
        }

        DestroyNativeMeshResources();

        VkAttachmentDescription colorAttachment{};
        colorAttachment.format = m_swapchainFormat;
        colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAttachment.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        colorAttachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentDescription depthAttachment{};
        depthAttachment.format = VK_FORMAT_D32_SFLOAT;
        depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
        depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        depthAttachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkAttachmentReference colorRef{};
        colorRef.attachment = 0;
        colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

        VkAttachmentReference depthRef{};
        depthRef.attachment = 1;
        depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

        VkSubpassDescription subpass{};
        subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subpass.colorAttachmentCount = 1;
        subpass.pColorAttachments = &colorRef;
        subpass.pDepthStencilAttachment = &depthRef;

        const VkAttachmentDescription attachments[] = { colorAttachment, depthAttachment };
        VkRenderPassCreateInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        renderPassInfo.attachmentCount = static_cast<uint32_t>(std::size(attachments));
        renderPassInfo.pAttachments = attachments;
        renderPassInfo.subpassCount = 1;
        renderPassInfo.pSubpasses = &subpass;
        if (vkCreateRenderPass(m_device, &renderPassInfo, nullptr, &m_nativeMeshRenderPass) != VK_SUCCESS) {
            DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: vkCreateRenderPass failed.\n");
            DestroyNativeMeshResources();
            return false;
        }

        if (!CreateNativeMeshDefaultTextures()) {
            return false;
        }
        if (!CreateNativeMeshTextureSetLayout()) {
            return false;
        }

        // --- directional shadow map (offscreen depth target + caster pipelines + comparison
        // sampler). Non-fatal on failure: VulkanShadowMap always leaves a valid dummy depth
        // view/sampler behind even when the real map couldn't be built, so the texture descriptor
        // set below always has something valid to bind at t3/s3, and rendering simply falls back
        // to unshadowed lighting (same contract as DirectX 11's m_shadowMap). ---
        {
            // Kept in step with kNativeShadowMapResolution in RendererNativeFrame.cpp, which sizes
            // desc.shadowMapResolution and the light frustum's texel-world size to match.
            constexpr uint32_t kNativeShadowMapResolution = 2048u;
            if (!m_nativeShadowMap.Initialize(m_device, m_physicalDevice, m_commandPool, m_graphicsQueue,
                                              kNativeShadowMapResolution)) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: shadow map unavailable, "
                         "rendering without cast shadows.\n");
            }
        }

        // --- runtime (screen-space) ambient occlusion: its own depth+normal prepass, SSAO pass and
        // blur, all sized to the swapchain. Lives here, next to the shadow map, for the same
        // reason: this function is already the one that reruns whenever the swapchain image views
        // change, so a resize rebuilds the AO targets at the new extent without any extra
        // bookkeeping. Non-fatal on failure, exactly like the shadow map -- VulkanAmbientOcclusion
        // keeps a white (no-occlusion) view bindable and the frame renders without runtime AO. ---
        if (!m_nativeAmbientOcclusion.Initialize(m_device, m_physicalDevice, m_commandPool,
                                                 m_graphicsQueue, m_swapchainExtent)) {
            DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: runtime ambient occlusion "
                     "unavailable, rendering without it.\n");
        }

        if (!CreateNativeMeshFrameConstants()) {
            return false;
        }
        if (!CreateNativeMeshPipelines()) {
            return false;
        }
        if (!CreateNativeMeshFramebuffers()) {
            return false;
        }
        if (!CreateNativeMeshTexturePool()) {
            return false;
        }

        return true;
    }
} // namespace SasamiEngine::Renderer::Backends::Vulkan
#endif
