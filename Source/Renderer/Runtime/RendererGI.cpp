// RendererGI.cpp
// The renderer's side of GlobalIlluminationSystem (Renderer/GI): hands it the device and the frame state
// the probe bake and the surface cache read (readiness, lights, settings). The bake, its cache on disk
// and the surface cache sun light live in the system.
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Passes/Lighting/LightmapResolveRenderPass.h"

namespace SasamiEngine::inline Renderer::Runtime
{
    bool RenderEngine::SaveGIProbeCache(const std::string& path, uint64_t stateHash)
    {
        return m_gi.SaveProbeCache(m_device.get(), path, stateHash);
    }

    bool RenderEngine::LoadGIProbeCache(const std::string& path, uint64_t stateHash)
    {
        return m_gi.LoadProbeCache(m_device.get(), path, stateHash);
    }

    void RenderEngine::FitProbeGridToScene(float bMinX, float bMinY, float bMinZ,
                                           float bMaxX, float bMaxY, float bMaxZ,
                                           float margin)
    {
        m_gi.FitProbeGridToScene(m_device.get(), bMinX, bMinY, bMinZ, bMaxX, bMaxY, bMaxZ, margin);
    }

    bool RenderEngine::FitProbeGridToSceneAuto(float margin, std::uint32_t probeBudget)
    {
        return m_gi.FitProbeGridToSceneAuto(m_device.get(), margin, probeBudget);
    }

    float RenderEngine::SetProbeGridSpacingInBox(float targetSpacing, const float boxMin[3], const float boxMax[3],
                                                 float margin, std::uint32_t probeBudget)
    {
        return m_gi.SetProbeGridSpacingInBox(m_device.get(), targetSpacing, boxMin, boxMax, margin, probeBudget);
    }

    void RenderEngine::SetGISparseProbes(bool enabled)
    {
        m_gi.SetSparseProbes(m_device.get(), enabled);
    }

    float RenderEngine::SetProbeGridSpacing(float targetSpacing, std::uint32_t probeBudget)
    {
        return m_gi.SetProbeGridSpacing(m_device.get(), targetSpacing, probeBudget);
    }

    void RenderEngine::StepGIBake(CommandList* cmdList)
    {
        GlobalIlluminationSystem::BakeStepInputs inputs{};
        inputs.giReady = m_readyState.IsFeatureReady(m_readyState.giReady);
        inputs.swrtReady = m_readyState.IsFeatureReady(m_readyState.swrtReady);
        inputs.skyRadianceScale = m_settings.giSkyRadianceScale;
        inputs.punctualLightFalloff = static_cast<uint32_t>(m_settings.punctualLightFalloff);
        m_gi.StepBake(inputs, m_lightSystem, m_device.get(), cmdList);
    }

    void RenderEngine::SetSurfaceCacheScene(std::shared_ptr<SurfaceCache::SurfaceCacheScene> scene)
    {
        m_gi.SetSurfaceCacheScene(std::move(scene));
    }

    void RenderEngine::StepSurfaceCacheBvh(CommandList* cmdList)
    {
        m_gi.StepSurfaceCacheBvh(m_readyState.IsFeatureReady(m_readyState.swrtReady), m_device.get(), cmdList);
    }

    bool RenderEngine::LightSurfaceCacheSun(const SurfaceCache::SurfaceCacheSunSettings& settings, bool& outPending, std::string& outError)
    {
        return m_gi.LightSurfaceCacheSun(settings, m_lightSystem, m_device.get(), outPending, outError);
    }

    void RenderEngine::SetLightmapScene(std::shared_ptr<Lightmap::LightmapScene> scene)
    {
        m_gi.SetLightmapScene(std::move(scene));
    }

    bool RenderEngine::BakeLightmapSun(const SurfaceCache::SurfaceCacheSunSettings& settings, bool& outPending, std::string& outError)
    {
        if (!m_gi.BakeLightmapSun(settings, m_lightSystem, m_device.get(), outPending, outError))
            return false;
        // The resolve pass draws the new page from the next frame on.
        return m_passes.lightmapResolveRenderPass &&
               m_passes.lightmapResolveRenderPass->Upload(*m_device, *m_gi.GetLightmapScene(), outError);
    }
}
