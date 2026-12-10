#include "Renderer/Runtime/Renderer.h"

#include "Renderer/Passes/Fluid/FluidSurfaceRenderPass.h"
#include "Renderer/Passes/Fluid/FluidDebugParticlesRenderPass.h"
#include "Renderer/Passes/Fluid/SmokeVolumeRenderPass.h"
#include "Renderer/Passes/Geometry/CrowdRenderPass.h"
#include "Renderer/Passes/Geometry/WireframeOverlayRenderPass.h"
#include "Renderer/Passes/Geometry/DeferredDecalRenderPass.h"
#include "Renderer/Passes/Lighting/ContactShadowRenderPass.h"
#include "Renderer/Passes/Lighting/LightmapResolveRenderPass.h"
#include "Renderer/Passes/Lighting/SubsurfaceScatteringRenderPass.h"
#include "Renderer/Passes/Lighting/DeferredLightingRenderPass.h"
#include "Renderer/Passes/Particles/ParticleRenderPass.h"
#include "Renderer/Passes/Sky/VolumetricCloudRenderPass.h"
#include "Renderer/Passes/Lighting/VolumetricFogRenderPass.h"
#include "Renderer/Passes/Sky/AerialPerspectiveRenderPass.h"
#include "Renderer/Fog/FroxelFogVolume.h"

// Settings accessors that forward to optional render passes. They live here, not inline in
// Renderer.h, so that header only needs forward declarations of the pass classes.
namespace SasamiEngine::inline Renderer::Runtime
{
    void RenderEngine::SetCloudCover(float v)
    {
        m_settings.cloudCover = v;
        if (m_passes.volumetricCloudRenderPass) m_passes.volumetricCloudRenderPass->SetCloudCover(v);
    }

    void RenderEngine::SetCloudDensity(float v)
    {
        m_settings.cloudDensity = v;
        if (m_passes.volumetricCloudRenderPass) m_passes.volumetricCloudRenderPass->SetCloudDensity(v);
    }

    void RenderEngine::SetCloudWindSpeed(float v)
    {
        m_settings.cloudWindSpeed = v;
        if (m_passes.volumetricCloudRenderPass) m_passes.volumetricCloudRenderPass->SetWindSpeed(v);
    }

    void RenderEngine::SetCloudBaseAlt(float v)
    {
        m_settings.cloudBaseAlt = v;
        if (m_passes.volumetricCloudRenderPass) m_passes.volumetricCloudRenderPass->SetCloudBaseAlt(v);
    }

    void RenderEngine::SetCloudTopAlt(float v)
    {
        m_settings.cloudTopAlt = v;
        if (m_passes.volumetricCloudRenderPass) m_passes.volumetricCloudRenderPass->SetCloudTopAlt(v);
    }

    VolumetricFogSettings RenderEngine::GetVolumetricFogSettings() const
    {
        return m_passes.volumetricFogRenderPass ? m_passes.volumetricFogRenderPass->GetSettings() : VolumetricFogSettings{};
    }

    void RenderEngine::SetVolumetricFogSettings(const VolumetricFogSettings& settings)
    {
        if (!m_passes.volumetricFogRenderPass) {
            return;
        }
        m_passes.volumetricFogRenderPass->SetSettings(settings);
        if (settings.enabled && settings.froxel && m_device) {
            // Created on first use (2.25 MB). Until it exists the pass falls back to the per-pixel march.
            if (!m_froxelFogVolume) {
                m_froxelFogVolume = std::make_unique<FroxelFogVolume>();
            }
            if (m_froxelFogVolume->Initialize(*m_device, m_srvAllocator)) {
                m_passes.volumetricFogRenderPass->SetFroxelVolume(m_froxelFogVolume.get());
            }
        }
        EnsureVolumetricFogPassInserted();
    }

    AerialPerspectiveSettings RenderEngine::GetAerialPerspectiveSettings() const
    {
        return m_passes.aerialPerspectiveRenderPass ? m_passes.aerialPerspectiveRenderPass->GetSettings() : AerialPerspectiveSettings{};
    }

    void RenderEngine::SetAerialPerspectiveSettings(const AerialPerspectiveSettings& settings)
    {
        if (m_passes.aerialPerspectiveRenderPass) {
            m_passes.aerialPerspectiveRenderPass->SetSettings(settings);
        }
        EnsureAerialPerspectivePassInserted();
    }

    bool RenderEngine::IsAerialPerspectiveActive() const
    {
        return m_passes.aerialPerspectiveRenderPass && m_passes.aerialPerspectiveRenderPass->IsActive();
    }

    void RenderEngine::UpdateAerialPerspectiveCamera()
    {
        AerialPerspectiveCamera camera;
        if (m_passes.aerialPerspectiveRenderPass) {
            const AerialPerspectiveSettings& settings = m_passes.aerialPerspectiveRenderPass->GetSettings();
            camera.enabled = settings.enabled && m_skybox.GetAtmosphereSky().enabled;
            camera.maxKm = settings.maxKm;
        }
        std::copy(m_cameraState.GetForward(), m_cameraState.GetForward() + 3, camera.forward);
        std::copy(m_cameraState.GetRight(), m_cameraState.GetRight() + 3, camera.right);
        std::copy(m_cameraState.GetUp(), m_cameraState.GetUp() + 3, camera.up);
        camera.tanHalfFovY = m_cameraState.GetTanHalfFovY();
        camera.aspectRatio = m_cameraState.GetAspectRatio();
        m_skybox.SetAerialPerspectiveCamera(camera);
    }

    void RenderEngine::TickVolumetricCloudNoise()
    {
        if (!m_passes.volumetricCloudRenderPass || !m_settings.volumetricCloudEnabled || !m_device) {
            return;
        }
        Clouds::CloudNoiseTextures& noise = m_passes.volumetricCloudRenderPass->GetNoiseTextures();
        if (!noise.IsInitialized() && !noise.Initialize(*m_device, m_srvAllocator)) {
            return;
        }
        noise.Tick(m_passes.volumetricCloudRenderPass->GetNoiseMode() == CloudNoiseMode::Texture);
    }

    bool RenderEngine::GetFluidSurfaceEnabled() const
    {
        return m_passes.fluidSurfaceRenderPass ? m_passes.fluidSurfaceRenderPass->IsEnabled() : false;
    }

    void RenderEngine::SetFluidSurfaceEnabled(bool e)
    {
        if (m_passes.fluidSurfaceRenderPass)
        {
            m_passes.fluidSurfaceRenderPass->SetEnabled(e);
            if (e) EnsureFluidSurfacePassInserted();
        }
    }

    bool RenderEngine::GetFluidDebugParticlesEnabled() const
    {
        return m_passes.fluidDebugParticlesRenderPass ? m_passes.fluidDebugParticlesRenderPass->IsEnabled() : false;
    }

    void RenderEngine::SetFluidDebugParticlesEnabled(bool e)
    {
        if (m_passes.fluidDebugParticlesRenderPass)
        {
            m_passes.fluidDebugParticlesRenderPass->SetEnabled(e);
            if (e) EnsureFluidDebugParticlesPassInserted();
        }
    }

    bool RenderEngine::GetSmokeEnabled() const
    {
        return m_passes.smokeVolumeRenderPass ? m_passes.smokeVolumeRenderPass->IsEnabled() : false;
    }

    void RenderEngine::SetSmokeEnabled(bool e)
    {
        m_smokeSim.SetEnabled(e);
        if (m_passes.smokeVolumeRenderPass)
        {
            m_passes.smokeVolumeRenderPass->SetEnabled(e);
            if (e) EnsureSmokeVolumePassInserted();
        }
    }

    float RenderEngine::GetFluidRefractionStrength() const
    {
        return m_passes.fluidSurfaceRenderPass ? m_passes.fluidSurfaceRenderPass->GetRefractionStrength() : 0.0f;
    }

    void RenderEngine::SetFluidRefractionStrength(float s)
    {
        if (m_passes.fluidSurfaceRenderPass) m_passes.fluidSurfaceRenderPass->SetRefractionStrength(s);
    }

    bool RenderEngine::GetParticlesEnabled() const
    {
        return m_passes.particleRenderPass ? m_passes.particleRenderPass->IsEnabled() : false;
    }

    void RenderEngine::SetParticlesEnabled(bool e)
    {
        if (m_passes.particleRenderPass)
        {
            m_passes.particleRenderPass->SetEnabled(e);
            if (e) EnsureParticlePassInserted();
        }
    }

    bool RenderEngine::GetCrowdEnabled() const
    {
        return m_passes.crowdRenderPass ? m_passes.crowdRenderPass->IsEnabled() : false;
    }

    void RenderEngine::SetCrowdEnabled(bool e)
    {
        if (m_passes.crowdRenderPass)
        {
            m_passes.crowdRenderPass->SetEnabled(e);
            if (e) EnsureCrowdPassInserted();
        }
    }

    void RenderEngine::SetContactShadowMaskActive(bool active)
    {
        m_contactShadowMaskActiveThisFrame = active;
        m_lightSystem.SetContactShadowMaskActive(active);
        for (const auto& pass : m_passes.contactShadowRenderPasses) {
            if (pass) pass->SetActive(active);
        }
    }

    void RenderEngine::SetLightmapScreenActive(bool active)
    {
        m_lightmapScreenActiveThisFrame = active;
        m_lightSystem.SetLightmapSunMode(active ? m_lightmapMode : 0u);
        if (m_passes.lightmapResolveRenderPass) m_passes.lightmapResolveRenderPass->SetActive(active);
    }

    void RenderEngine::SetSubsurfaceActive(bool active)
    {
        m_subsurfaceActiveThisFrame = active;
        m_lightSystem.SetSubsurfaceParams(active, m_subsurfaceMaxRadius, m_subsurfaceTransmission);
        if (m_passes.lightingRenderPass) m_passes.lightingRenderPass->SetSubsurfaceActive(active);
        for (const auto& pass : m_passes.subsurfaceRenderPasses) {
            if (pass) pass->SetActive(active);
        }
    }

    bool RenderEngine::GetWireframeOverlayEnabled() const
    {
        return m_passes.wireframeOverlayRenderPass ? m_passes.wireframeOverlayRenderPass->IsEnabled() : false;
    }

    void RenderEngine::SetWireframeOverlayEnabled(bool e)
    {
        if (m_passes.wireframeOverlayRenderPass)
        {
            m_passes.wireframeOverlayRenderPass->SetEnabled(e);
            if (e) EnsureWireframeOverlayPassInserted();
        }
    }

    int RenderEngine::GetDecalMode() const
    {
        if (m_passes.deferredDecalRenderPass && m_passes.deferredDecalRenderPass->IsEnabled()) return 1;
        return m_lightSystem.GetClusteredDecals() != nullptr ? 2 : 0;
    }

    void RenderEngine::SetDecalMode(int mode)
    {
        if (m_passes.deferredDecalRenderPass)
        {
            m_passes.deferredDecalRenderPass->SetEnabled(mode == 1);
            if (mode == 1) EnsureDeferredDecalPassInserted();
            // Clustered reads the pass's list in place; the pass object lives as long as the engine.
            m_lightSystem.SetClusteredDecals(mode == 2 ? &m_passes.deferredDecalRenderPass->GetDecals() : nullptr);
        }
    }
}
