// RendererVirtualShadow.cpp
// RenderEngine side of the virtual shadow map (`render.vsm`): turns the VSM-V3b frame pass on and
// off, reports its status and runs the one-shot GPU checks on the pass's device-lifetime instances.
#include "Renderer/Runtime/RendererPasses.h"
#include "Renderer/VirtualShadow/GpuVirtualShadowSelfTest.h"

import Sasami.Common;

namespace SasamiEngine::inline Renderer::Runtime
{
    namespace
    {
        bool EnsureFrameRenderer(VirtualShadow::VirtualShadowRenderPass* pass, IRHIDevice* device, std::string& outError)
        {
            if (!pass || !device) {
                outError = "no RHI device";
                return false;
            }
            return pass->FrameRenderer().Initialize(*device, outError);
        }
    }

    bool RenderEngine::SetVirtualShadowFrameEnabled(bool enabled, std::string& outError)
    {
        VirtualShadow::VirtualShadowRenderPass* pass = m_passes.virtualShadowRenderPass.get();
        if (enabled && !EnsureFrameRenderer(pass, m_device.get(), outError)) {
            DebugLog(("[VirtualShadow] frame path not enabled: " + outError + "\n").c_str());
            return false;
        }
        if (pass) {
            if (enabled && !pass->IsEnabled()) {
                pass->FrameRenderer().ResetStatus();
            }
            pass->SetEnabled(enabled);
        }
        EnsureVirtualShadowPassInserted();
        if (enabled && !HasRenderPass("VirtualShadow")) {
            // No Lighting pass in this sequence (a preset without it): nothing would run, so stay off.
            pass->SetEnabled(false);
            outError = "no Lighting pass to insert the VirtualShadow pass before";
            DebugLog(("[VirtualShadow] frame path not enabled: " + outError + "\n").c_str());
            return false;
        }
        DebugLog(enabled ? "[VirtualShadow] frame path on\n" : "[VirtualShadow] frame path off\n");
        return true;
    }

    bool RenderEngine::IsVirtualShadowFrameEnabled() const
    {
        return m_passes.virtualShadowRenderPass && m_passes.virtualShadowRenderPass->IsEnabled();
    }

    std::string RenderEngine::DescribeVirtualShadowStatus() const
    {
        if (!m_passes.virtualShadowRenderPass) {
            return "enabled=0 initialized=0";
        }
        const VirtualShadow::VirtualShadowFrameRenderer& renderer = m_passes.virtualShadowRenderPass->FrameRenderer();
        return std::string("enabled=") + (IsVirtualShadowFrameEnabled() ? "1" : "0") +
               " inGraph=" + (HasRenderPass("VirtualShadow") ? "1" : "0") +
               " initialized=" + (renderer.IsInitialized() ? "1" : "0") + " " + renderer.DescribeStatus();
    }

    std::string RenderEngine::RunVirtualShadowCheck(bool raster, uint32_t width, uint32_t height)
    {
        VirtualShadow::VirtualShadowRenderPass* pass = m_passes.virtualShadowRenderPass.get();
        std::string error;
        if (!EnsureFrameRenderer(pass, m_device.get(), error)) {
            return "ERR " + error;
        }
        VirtualShadow::VirtualShadowFrameRenderer& renderer = pass->FrameRenderer();
        return raster ? VirtualShadow::RunGpuVirtualShadowRasterCheck(renderer.Rasterizer(), width, height)
                      : VirtualShadow::RunGpuVirtualShadowCheck(renderer.PageBuilder(), width, height);
    }
}
