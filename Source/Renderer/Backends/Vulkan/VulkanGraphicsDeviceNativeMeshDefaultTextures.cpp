// VulkanGraphicsDeviceNativeMeshDefaultTextures.cpp
// Samplers and the 1x1 white dummy texture / ambient cube of the static native mesh path.
#include "Renderer/Backends/Vulkan/VulkanGraphicsDevice.h"
#include "Renderer/Backends/Vulkan/VulkanGraphicsDeviceUtils.h"

#if RHI_VULKAN

#include "Common/Tools/DebugOutput.h"

#include <cstdint>

namespace SasamiEngine::Renderer::Backends::Vulkan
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
        if (!CreateWhiteDummyImage(kLogPrefix, 1, m_nativeMeshDummyImage, m_nativeMeshDummyMemory,
                                   m_nativeMeshDummyImageView, "dummy")) {
            DestroyNativeMeshResources();
            return false;
        }

        // --- 1x1x6 white dummy ambient cube (bound when desc.ambientCubeSrv is 0 or unresolved;
        // CreateWhiteDummyImage lives in VulkanGraphicsDeviceResource.cpp, shared with the sky) ---
        if (!CreateWhiteDummyImage(kLogPrefix, 6, m_nativeMeshDummyAmbientCubeImage, m_nativeMeshDummyAmbientCubeMemory,
                                   m_nativeMeshDummyAmbientCubeImageView, "dummy ambient cube")) {
            DestroyNativeMeshResources();
            return false;
        }

        return true;
    }
} // namespace SasamiEngine::Renderer::Backends::Vulkan
#endif
