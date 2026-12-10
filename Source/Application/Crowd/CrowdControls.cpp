#include "Application/Crowd/CrowdControls.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Loader/CrowdVatAssetLoader.h"
#include "Renderer/Passes/Geometry/CrowdRenderPass.h"
#include "Renderer/Runtime/Renderer.h"

namespace SasamiEngine::inline Application::Crowd
{
    bool CrowdControls::IsInitialized() const
    {
        return m_app.IsRendererReady() && Internal::RendererAccess::Get(m_app).GetCrowdSystem().IsInitialized();
    }

    uint32_t CrowdControls::AgentCount() const
    {
        return Internal::RendererAccess::Get(m_app).GetCrowdSystem().AgentCount();
    }

    bool CrowdControls::SpawnFoxes(uint32_t count, float halfExtent, uint32_t seed, float height, std::string& error)
    {
        auto& renderer = Internal::RendererAccess::Get(m_app);
        auto& crowd = renderer.GetCrowdSystem();
        if (!crowd.HasAsset() &&
            !Loader::LoadCrowdVatAsset(crowd, Loader::CROWD_FOX_MODEL_PATH, Renderer::Crowd::VatMode::Vertex, 30.0f, error)) {
            return false;
        }
        crowd.SetTargetHeight(height);
        if (!crowd.Spawn(count, halfExtent, seed, error)) {
            error.insert(0, "spawn: ");
            return false;
        }
        renderer.SetCrowdEnabled(count > 0);
        return true;
    }

    bool CrowdControls::SetGroundHeightField(const float* heights, uint32_t resolution, float minX, float minZ,
                                             float cellSize, std::string& error)
    {
        return Internal::RendererAccess::Get(m_app).GetCrowdSystem().SetHeightField(heights, resolution, minX, minZ,
                                                                                     cellSize, error);
    }

    UpdateMode CrowdControls::GetUpdateMode() const
    {
        switch (Internal::RendererAccess::Get(m_app).GetCrowdSystem().GetUpdateMode()) {
        case Renderer::Crowd::CrowdUpdateMode::Off: return UpdateMode::Off;
        case Renderer::Crowd::CrowdUpdateMode::Cpu: return UpdateMode::Cpu;
        case Renderer::Crowd::CrowdUpdateMode::Gpu: return UpdateMode::Gpu;
        }
        return UpdateMode::Off;
    }

    bool CrowdControls::SetUpdateMode(UpdateMode mode, std::string& error)
    {
        auto& crowd = Internal::RendererAccess::Get(m_app).GetCrowdSystem();
        switch (mode) {
        case UpdateMode::Off: return crowd.SetUpdateMode(Renderer::Crowd::CrowdUpdateMode::Off, error);
        case UpdateMode::Cpu: return crowd.SetUpdateMode(Renderer::Crowd::CrowdUpdateMode::Cpu, error);
        case UpdateMode::Gpu: return crowd.SetUpdateMode(Renderer::Crowd::CrowdUpdateMode::Gpu, error);
        }
        error = "Invalid crowd update mode.";
        return false;
    }

    CullSettings CrowdControls::GetCullSettings() const
    {
        const auto& cull = Internal::RendererAccess::Get(m_app).GetCrowdSystem().CullSettings();
        return {cull.enabled, cull.frustum, {cull.lodDistance[0], cull.lodDistance[1]}, cull.forceLod};
    }

    void CrowdControls::SetCullSettings(const CullSettings& settings)
    {
        auto& cull = Internal::RendererAccess::Get(m_app).GetCrowdSystem().CullSettings();
        cull.enabled = settings.enabled;
        cull.frustum = settings.frustum;
        cull.lodDistance[0] = settings.lodDistance[0];
        cull.lodDistance[1] = settings.lodDistance[1];
        cull.forceLod = settings.forceLod;
    }

    std::optional<bool> CrowdControls::GetCastShadows() const
    {
        if (const auto* pass = Internal::RendererAccess::Get(m_app).GetCrowdRenderPass()) {
            return pass->GetCastShadows();
        }
        return std::nullopt;
    }

    void CrowdControls::SetCastShadows(bool enabled)
    {
        if (auto* pass = Internal::RendererAccess::Get(m_app).GetCrowdRenderPass()) {
            pass->SetCastShadows(enabled);
        }
    }

    bool CrowdControls::CanReadVisibleCounts() const
    {
        const auto& culler = Internal::RendererAccess::Get(m_app).GetCrowdSystem().Culler();
        return culler.IsInitialized() && culler.RecordedLodCount() > 0;
    }

    std::vector<uint32_t> CrowdControls::ReadVisibleCounts(std::string& error)
    {
        std::vector<uint32_t> counts(CROWD_MAX_LODS);
        if (!Internal::RendererAccess::Get(m_app).GetCrowdSystem().Culler().ReadVisibleCounts(counts.data(), error)) {
            counts.clear();
        }
        return counts;
    }
}
