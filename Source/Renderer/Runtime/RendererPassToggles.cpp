#include "Renderer/Runtime/Renderer.h"

#include "Renderer/Passes/Fluid/FluidSurfaceRenderPass.h"
#include "Renderer/Passes/Fluid/SmokeVolumeRenderPass.h"
#include "Renderer/Passes/Geometry/CrowdRenderPass.h"
#include "Renderer/Passes/Geometry/WireframeOverlayRenderPass.h"
#include "Renderer/Passes/Lighting/ContactShadowRenderPass.h"
#include "Renderer/Passes/Particles/ParticleRenderPass.h"
#include "Renderer/Passes/Sky/VolumetricCloudRenderPass.h"
#include "Renderer/Passes/Lighting/VolumetricFogRenderPass.h"
#include "Renderer/Fog/FroxelFogVolume.h"

// Settings accessors that forward to optional render passes. They live here, not inline in
// Renderer.h, so that header only needs forward declarations of the pass classes.
namespace SasamiEngine::Render
{
    void Renderer::SetCloudCover(float v)
    {
        m_settings.cloudCover = v;
        if (m_volumetricCloudRenderPass) m_volumetricCloudRenderPass->SetCloudCover(v);
    }

    void Renderer::SetCloudDensity(float v)
    {
        m_settings.cloudDensity = v;
        if (m_volumetricCloudRenderPass) m_volumetricCloudRenderPass->SetCloudDensity(v);
    }

    void Renderer::SetCloudWindSpeed(float v)
    {
        m_settings.cloudWindSpeed = v;
        if (m_volumetricCloudRenderPass) m_volumetricCloudRenderPass->SetWindSpeed(v);
    }

    void Renderer::SetCloudBaseAlt(float v)
    {
        m_settings.cloudBaseAlt = v;
        if (m_volumetricCloudRenderPass) m_volumetricCloudRenderPass->SetCloudBaseAlt(v);
    }

    void Renderer::SetCloudTopAlt(float v)
    {
        m_settings.cloudTopAlt = v;
        if (m_volumetricCloudRenderPass) m_volumetricCloudRenderPass->SetCloudTopAlt(v);
    }

    VolumetricFogSettings Renderer::GetVolumetricFogSettings() const
    {
        return m_volumetricFogRenderPass ? m_volumetricFogRenderPass->GetSettings() : VolumetricFogSettings{};
    }

    void Renderer::SetVolumetricFogSettings(const VolumetricFogSettings& settings)
    {
        if (!m_volumetricFogRenderPass) {
            return;
        }
        m_volumetricFogRenderPass->SetSettings(settings);
        if (settings.enabled && settings.froxel && m_device) {
            // Created on first use (2.25 MB). Until it exists the pass falls back to the per-pixel march.
            if (!m_froxelFogVolume) {
                m_froxelFogVolume = std::make_unique<FroxelFogVolume>();
            }
            if (m_froxelFogVolume->Initialize(*m_device, m_srvAllocator)) {
                m_volumetricFogRenderPass->SetFroxelVolume(m_froxelFogVolume.get());
            }
        }
        EnsureVolumetricFogPassInserted();
    }

    void Renderer::TickVolumetricCloudNoise()
    {
        if (!m_volumetricCloudRenderPass || !m_settings.volumetricCloudEnabled || !m_device) {
            return;
        }
        Clouds::CloudNoiseTextures& noise = m_volumetricCloudRenderPass->GetNoiseTextures();
        if (!noise.IsInitialized() && !noise.Initialize(*m_device, m_srvAllocator)) {
            return;
        }
        noise.Tick(m_volumetricCloudRenderPass->GetNoiseMode() == CloudNoiseMode::Texture);
    }

    bool Renderer::GetFluidSurfaceEnabled() const
    {
        return m_fluidSurfaceRenderPass ? m_fluidSurfaceRenderPass->IsEnabled() : false;
    }

    void Renderer::SetFluidSurfaceEnabled(bool e)
    {
        if (m_fluidSurfaceRenderPass)
        {
            m_fluidSurfaceRenderPass->SetEnabled(e);
            if (e) EnsureFluidSurfacePassInserted();
        }
    }

    bool Renderer::GetSmokeEnabled() const
    {
        return m_smokeVolumeRenderPass ? m_smokeVolumeRenderPass->IsEnabled() : false;
    }

    void Renderer::SetSmokeEnabled(bool e)
    {
        m_smokeSim.SetEnabled(e);
        if (m_smokeVolumeRenderPass)
        {
            m_smokeVolumeRenderPass->SetEnabled(e);
            if (e) EnsureSmokeVolumePassInserted();
        }
    }

    float Renderer::GetFluidRefractionStrength() const
    {
        return m_fluidSurfaceRenderPass ? m_fluidSurfaceRenderPass->GetRefractionStrength() : 0.0f;
    }

    void Renderer::SetFluidRefractionStrength(float s)
    {
        if (m_fluidSurfaceRenderPass) m_fluidSurfaceRenderPass->SetRefractionStrength(s);
    }

    bool Renderer::GetParticlesEnabled() const
    {
        return m_particleRenderPass ? m_particleRenderPass->IsEnabled() : false;
    }

    void Renderer::SetParticlesEnabled(bool e)
    {
        if (m_particleRenderPass)
        {
            m_particleRenderPass->SetEnabled(e);
            if (e) EnsureParticlePassInserted();
        }
    }

    bool Renderer::GetCrowdEnabled() const
    {
        return m_crowdRenderPass ? m_crowdRenderPass->IsEnabled() : false;
    }

    void Renderer::SetCrowdEnabled(bool e)
    {
        if (m_crowdRenderPass)
        {
            m_crowdRenderPass->SetEnabled(e);
            if (e) EnsureCrowdPassInserted();
        }
    }

    void Renderer::SetContactShadowMaskActive(bool active)
    {
        m_contactShadowMaskActiveThisFrame = active;
        m_lightSystem.SetContactShadowMaskActive(active);
        for (const auto& pass : m_contactShadowRenderPasses) {
            if (pass) pass->SetActive(active);
        }
    }

    bool Renderer::GetWireframeOverlayEnabled() const
    {
        return m_wireframeOverlayRenderPass ? m_wireframeOverlayRenderPass->IsEnabled() : false;
    }

    void Renderer::SetWireframeOverlayEnabled(bool e)
    {
        if (m_wireframeOverlayRenderPass)
        {
            m_wireframeOverlayRenderPass->SetEnabled(e);
            if (e) EnsureWireframeOverlayPassInserted();
        }
    }
}
