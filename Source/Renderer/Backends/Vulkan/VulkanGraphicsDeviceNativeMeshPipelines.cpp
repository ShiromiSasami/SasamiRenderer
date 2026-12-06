// VulkanGraphicsDeviceNativeMeshPipelines.cpp
// Frame constants, pipeline layout, pipelines and depth/framebuffers of the static native mesh path.
#include "Renderer/Backends/Vulkan/VulkanGraphicsDevice.h"
#include "Renderer/Backends/Vulkan/VulkanGraphicsDeviceUtils.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#if RHI_VULKAN

import Sasami.Common;

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>

namespace SasamiEngine::Renderer::Backends::Vulkan
{
    // Called from EnsureNativeMeshResources after the shadow map and AO are initialized.
    bool VulkanGraphicsDevice::CreateNativeMeshFrameConstants()
    {
        // --- per-frame constants UBO + its dedicated set1 (static mesh pipeline only; the skinned
        // pipeline instead adds a second binding to its existing set1 bone descriptor set -- see
        // VulkanGraphicsDeviceSkinnedMesh.cpp) ---
        {
            VkBufferCreateInfo frameBufInfo{};
            frameBufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
            frameBufInfo.size = sizeof(VulkanNativeMeshFrameConstants);
            frameBufInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
            frameBufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            if (vkCreateBuffer(m_device, &frameBufInfo, nullptr, &m_nativeMeshFrameUbo) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: frame UBO creation failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkMemoryRequirements frameReqs{};
            vkGetBufferMemoryRequirements(m_device, m_nativeMeshFrameUbo, &frameReqs);
            VkMemoryAllocateInfo frameAllocInfo{};
            frameAllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            frameAllocInfo.allocationSize = frameReqs.size;
            frameAllocInfo.memoryTypeIndex = FindMemoryType(frameReqs.memoryTypeBits,
                VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            if (frameAllocInfo.memoryTypeIndex == UINT32_MAX ||
                vkAllocateMemory(m_device, &frameAllocInfo, nullptr, &m_nativeMeshFrameUboMemory) != VK_SUCCESS ||
                vkBindBufferMemory(m_device, m_nativeMeshFrameUbo, m_nativeMeshFrameUboMemory, 0) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: frame UBO memory failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
            if (vkMapMemory(m_device, m_nativeMeshFrameUboMemory, 0, frameBufInfo.size, 0,
                            &m_nativeMeshFrameUboMapped) != VK_SUCCESS || !m_nativeMeshFrameUboMapped) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: frame UBO map failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkDescriptorSetLayoutBinding frameBinding{};
            frameBinding.binding = 0;
            frameBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            frameBinding.descriptorCount = 1;
            frameBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
            VkDescriptorSetLayoutCreateInfo frameLayoutInfo{};
            frameLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
            frameLayoutInfo.bindingCount = 1;
            frameLayoutInfo.pBindings = &frameBinding;
            if (vkCreateDescriptorSetLayout(m_device, &frameLayoutInfo, nullptr, &m_nativeMeshFrameDescSetLayout) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: frame descriptor set layout failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkDescriptorPoolSize framePoolSize{};
            framePoolSize.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            framePoolSize.descriptorCount = 1;
            VkDescriptorPoolCreateInfo framePoolInfo{};
            framePoolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            framePoolInfo.maxSets = 1;
            framePoolInfo.poolSizeCount = 1;
            framePoolInfo.pPoolSizes = &framePoolSize;
            if (vkCreateDescriptorPool(m_device, &framePoolInfo, nullptr, &m_nativeMeshFrameDescPool) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: frame descriptor pool failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkDescriptorSetAllocateInfo frameSetAlloc{};
            frameSetAlloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            frameSetAlloc.descriptorPool = m_nativeMeshFrameDescPool;
            frameSetAlloc.descriptorSetCount = 1;
            frameSetAlloc.pSetLayouts = &m_nativeMeshFrameDescSetLayout;
            if (vkAllocateDescriptorSets(m_device, &frameSetAlloc, &m_nativeMeshFrameDescSet) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: frame descriptor set alloc failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkDescriptorBufferInfo frameBufferInfo{};
            frameBufferInfo.buffer = m_nativeMeshFrameUbo;
            frameBufferInfo.range = sizeof(VulkanNativeMeshFrameConstants);
            VkWriteDescriptorSet frameWrite{};
            frameWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            frameWrite.dstSet = m_nativeMeshFrameDescSet;
            frameWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            frameWrite.descriptorCount = 1;
            frameWrite.pBufferInfo = &frameBufferInfo;
            vkUpdateDescriptorSets(m_device, 1, &frameWrite, 0, nullptr);
        }

        return true;
    }

    // Needs m_nativeMeshDescSetLayout, m_nativeMeshFrameDescSetLayout and the render pass.
    bool VulkanGraphicsDevice::CreateNativeMeshPipelines()
    {
        VkPushConstantRange pushRange{};
        pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        pushRange.offset = 0;
        pushRange.size = sizeof(VulkanNativeMeshPushConstants);

        const VkDescriptorSetLayout nativeMeshSetLayouts[] = {
            m_nativeMeshDescSetLayout,       // set0: textures (albedo/ambient/occlusion/shadow)
            m_nativeMeshFrameDescSetLayout,  // set1: per-frame constants
        };
        VkPipelineLayoutCreateInfo layoutInfo{};
        layoutInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layoutInfo.setLayoutCount         = static_cast<uint32_t>(std::size(nativeMeshSetLayouts));
        layoutInfo.pSetLayouts            = nativeMeshSetLayouts;
        layoutInfo.pushConstantRangeCount = 1;
        layoutInfo.pPushConstantRanges    = &pushRange;
        if (vkCreatePipelineLayout(m_device, &layoutInfo, nullptr, &m_nativeMeshPipelineLayout) != VK_SUCCESS) {
            DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: vkCreatePipelineLayout failed.\n");
            DestroyNativeMeshResources();
            return false;
        }

        Microsoft::WRL::ComPtr<ID3DBlob> vsBlob;
        Microsoft::WRL::ComPtr<ID3DBlob> psBlob;
        const std::filesystem::path shaderPath =
            ShaderCompilationService::GetShaderSourceRoot() / L"Backend" / L"Native" / L"NativeMesh.hlsl";
        if (!ShaderCompilationService::CompileShader(shaderPath, "VSMain", "vs_6_0", vsBlob, true) ||
            !ShaderCompilationService::CompileShader(shaderPath, "PSMain", "ps_6_0", psBlob, true)) {
            DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: SPIR-V shader compile failed.\n");
            DestroyNativeMeshResources();
            return false;
        }

        VkShaderModuleCreateInfo vsInfo{};
        vsInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        vsInfo.codeSize = vsBlob->GetBufferSize();
        vsInfo.pCode = static_cast<const uint32_t*>(vsBlob->GetBufferPointer());
        VkShaderModule vsModule = VK_NULL_HANDLE;
        if (vkCreateShaderModule(m_device, &vsInfo, nullptr, &vsModule) != VK_SUCCESS) {
            DestroyNativeMeshResources();
            return false;
        }

        VkShaderModuleCreateInfo psInfo{};
        psInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        psInfo.codeSize = psBlob->GetBufferSize();
        psInfo.pCode = static_cast<const uint32_t*>(psBlob->GetBufferPointer());
        VkShaderModule psModule = VK_NULL_HANDLE;
        if (vkCreateShaderModule(m_device, &psInfo, nullptr, &psModule) != VK_SUCCESS) {
            vkDestroyShaderModule(m_device, vsModule, nullptr);
            DestroyNativeMeshResources();
            return false;
        }

        VkPipelineShaderStageCreateInfo stages[2]{};
        stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        stages[0].module = vsModule;
        stages[0].pName = "VSMain";
        stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        stages[1].module = psModule;
        stages[1].pName = "PSMain";

        VkVertexInputBindingDescription binding{};
        binding.binding = 0;
        binding.stride = 48;
        binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

        std::array<VkVertexInputAttributeDescription, 4> attributes = {
            MakeNativeMeshAttribute(0, VK_FORMAT_R32G32B32_SFLOAT, 0),
            MakeNativeMeshAttribute(1, VK_FORMAT_R32G32B32_SFLOAT, 12),
            MakeNativeMeshAttribute(2, VK_FORMAT_R32G32B32A32_SFLOAT, 24),
            MakeNativeMeshAttribute(3, VK_FORMAT_R32G32_SFLOAT, 40),
        };

        VkPipelineVertexInputStateCreateInfo vertexInput{};
        vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertexInput.vertexBindingDescriptionCount = 1;
        vertexInput.pVertexBindingDescriptions = &binding;
        vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
        vertexInput.pVertexAttributeDescriptions = attributes.data();

        VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
        inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkPipelineViewportStateCreateInfo viewportState{};
        viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewportState.viewportCount = 1;
        viewportState.scissorCount = 1;

        VkPipelineRasterizationStateCreateInfo raster{};
        raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_NONE;
        raster.frontFace = VK_FRONT_FACE_CLOCKWISE;
        raster.lineWidth = 1.0f;

        VkPipelineMultisampleStateCreateInfo multisample{};
        multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

        VkPipelineDepthStencilStateCreateInfo depthStencil{};
        depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        depthStencil.depthTestEnable = VK_TRUE;
        depthStencil.depthWriteEnable = VK_TRUE;
        depthStencil.depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;  // Reverse-Z: near=1.0, far=0.0, so the nearest fragment wins with >=

        VkPipelineColorBlendAttachmentState blendAttachment{};
        blendAttachment.colorWriteMask =
            VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        // Opaque pass: no blending. The transparent copy below flips this on.
        blendAttachment.blendEnable = VK_FALSE;
        blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
        blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;

        VkPipelineColorBlendStateCreateInfo blend{};
        blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blend.attachmentCount = 1;
        blend.pAttachments = &blendAttachment;

        VkDynamicState dynamicStates[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
        VkPipelineDynamicStateCreateInfo dynamic{};
        dynamic.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic.dynamicStateCount = 2;
        dynamic.pDynamicStates = dynamicStates;

        VkGraphicsPipelineCreateInfo pipelineInfo{};
        pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipelineInfo.stageCount = 2;
        pipelineInfo.pStages = stages;
        pipelineInfo.pVertexInputState = &vertexInput;
        pipelineInfo.pInputAssemblyState = &inputAssembly;
        pipelineInfo.pViewportState = &viewportState;
        pipelineInfo.pRasterizationState = &raster;
        pipelineInfo.pMultisampleState = &multisample;
        pipelineInfo.pDepthStencilState = &depthStencil;
        pipelineInfo.pColorBlendState = &blend;
        pipelineInfo.pDynamicState = &dynamic;
        pipelineInfo.layout = m_nativeMeshPipelineLayout;
        pipelineInfo.renderPass = m_nativeMeshRenderPass;

        // Opaque pipeline: depthStencil/blendAttachment above are still in their opaque state
        // (depth write on, blend off). vkCreateGraphicsPipelines reads them by pointer at call
        // time, so the transparent variant below is built by mutating the same structs in place.
        const VkResult pipelineResult =
            vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_nativeMeshPipeline);
        if (pipelineResult != VK_SUCCESS) {
            DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: vkCreateGraphicsPipelines failed.\n");
            vkDestroyShaderModule(m_device, psModule, nullptr);
            vkDestroyShaderModule(m_device, vsModule, nullptr);
            DestroyNativeMeshResources();
            return false;
        }
        const VkCullModeFlags cullModes[2] = { VK_CULL_MODE_FRONT_BIT, VK_CULL_MODE_BACK_BIT };
        for (uint32_t i = 0; i < 2; ++i) {
            raster.cullMode = cullModes[i];
            if (vkCreateGraphicsPipelines(m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr,
                                          &m_nativeMeshCullPipelines[i]) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: cull vkCreateGraphicsPipelines failed.\n");
                vkDestroyShaderModule(m_device, psModule, nullptr);
                vkDestroyShaderModule(m_device, vsModule, nullptr);
                DestroyNativeMeshResources();
                return false;
            }
        }
        raster.cullMode = VK_CULL_MODE_NONE;

        // Transparent pipeline: keep depth testing so opaque geometry still occludes it, but
        // stop writing depth so overlapping transparent draws don't occlude one another out of
        // back-to-front order, and turn on standard alpha blending.
        blendAttachment.blendEnable = VK_TRUE;
        depthStencil.depthWriteEnable = VK_FALSE;
        const VkResult transparentPipelineResult = vkCreateGraphicsPipelines(
            m_device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &m_nativeMeshTransparentPipeline);
        vkDestroyShaderModule(m_device, psModule, nullptr);
        vkDestroyShaderModule(m_device, vsModule, nullptr);
        if (transparentPipelineResult != VK_SUCCESS) {
            DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: transparent vkCreateGraphicsPipelines failed.\n");
            DestroyNativeMeshResources();
            return false;
        }

        return true;
    }

    // One depth image + framebuffer per swapchain image view.
    bool VulkanGraphicsDevice::CreateNativeMeshFramebuffers()
    {
        const size_t imageCount = m_swapchainImageViews.size();
        m_nativeMeshDepthImages.resize(imageCount, VK_NULL_HANDLE);
        m_nativeMeshDepthMemory.resize(imageCount, VK_NULL_HANDLE);
        m_nativeMeshDepthViews.resize(imageCount, VK_NULL_HANDLE);
        m_nativeMeshFramebuffers.resize(imageCount, VK_NULL_HANDLE);

        for (size_t i = 0; i < m_swapchainImageViews.size(); ++i) {
            VkImageCreateInfo depthImageInfo{};
            depthImageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            depthImageInfo.imageType = VK_IMAGE_TYPE_2D;
            depthImageInfo.format = VK_FORMAT_D32_SFLOAT;
            depthImageInfo.extent = { m_swapchainExtent.width, m_swapchainExtent.height, 1u };
            depthImageInfo.mipLevels = 1;
            depthImageInfo.arrayLayers = 1;
            depthImageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
            depthImageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
            // SAMPLED_BIT so a later screen-space pass (ambient occlusion) can read this depth
            // back as a texture. Requesting it at creation costs nothing when unused, and the flag
            // cannot be added afterwards without recreating every swapchain-sized image.
            depthImageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            depthImageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            depthImageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (vkCreateImage(m_device, &depthImageInfo, nullptr, &m_nativeMeshDepthImages[i]) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: depth image creation failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkMemoryRequirements depthRequirements{};
            vkGetImageMemoryRequirements(m_device, m_nativeMeshDepthImages[i], &depthRequirements);
            VkMemoryAllocateInfo depthAllocateInfo{};
            depthAllocateInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
            depthAllocateInfo.allocationSize = depthRequirements.size;
            depthAllocateInfo.memoryTypeIndex =
                FindMemoryType(depthRequirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (depthAllocateInfo.memoryTypeIndex == UINT32_MAX ||
                vkAllocateMemory(m_device, &depthAllocateInfo, nullptr, &m_nativeMeshDepthMemory[i]) != VK_SUCCESS ||
                vkBindImageMemory(m_device, m_nativeMeshDepthImages[i], m_nativeMeshDepthMemory[i], 0) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: depth memory allocation failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkImageViewCreateInfo depthViewInfo{};
            depthViewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            depthViewInfo.image = m_nativeMeshDepthImages[i];
            depthViewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            depthViewInfo.format = VK_FORMAT_D32_SFLOAT;
            depthViewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            depthViewInfo.subresourceRange.baseMipLevel = 0;
            depthViewInfo.subresourceRange.levelCount = 1;
            depthViewInfo.subresourceRange.baseArrayLayer = 0;
            depthViewInfo.subresourceRange.layerCount = 1;
            if (vkCreateImageView(m_device, &depthViewInfo, nullptr, &m_nativeMeshDepthViews[i]) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: depth view creation failed.\n");
                DestroyNativeMeshResources();
                return false;
            }

            VkImageView framebufferAttachments[] = {
                m_swapchainImageViews[i],
                m_nativeMeshDepthViews[i],
            };
            VkFramebufferCreateInfo framebufferInfo{};
            framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            framebufferInfo.renderPass = m_nativeMeshRenderPass;
            framebufferInfo.attachmentCount = static_cast<uint32_t>(std::size(framebufferAttachments));
            framebufferInfo.pAttachments = framebufferAttachments;
            framebufferInfo.width = m_swapchainExtent.width;
            framebufferInfo.height = m_swapchainExtent.height;
            framebufferInfo.layers = 1;
            if (vkCreateFramebuffer(m_device, &framebufferInfo, nullptr, &m_nativeMeshFramebuffers[i]) != VK_SUCCESS) {
                DebugLog("VulkanGraphicsDevice::EnsureNativeMeshResources: vkCreateFramebuffer failed.\n");
                DestroyNativeMeshResources();
                return false;
            }
        }

        return true;
    }
} // namespace SasamiEngine::Renderer::Backends::Vulkan
#endif
