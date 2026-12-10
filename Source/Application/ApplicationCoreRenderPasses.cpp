// ApplicationCoreRenderPasses.cpp
// ApplicationCore render pass / render node graph management.
#include "ApplicationCore.h"
#include "RayMarchControls.h"

#include "Renderer/Passes/Core/RenderNode.h"
#include "Renderer/Passes/PostProcess/PostProcessRenderPass.h"
#include "Renderer/Passes/RayMarch/RayMarchRenderPass.h"
#include "Renderer/Runtime/Renderer.h"

namespace SasamiEngine::inline Application::Runtime
{
    void RayMarchControls::Install(ApplicationCore& app)
    {
        auto pass = std::make_shared<Renderer::RayMarchRenderPass>();
        std::vector<std::shared_ptr<Renderer::IRenderPass>> passes;
        passes.push_back(pass);
        passes.push_back(std::make_shared<Renderer::PostProcessRenderPass>());
        app.SetRenderNodePreset(std::make_shared<Renderer::RenderPassSequenceNode>("RayMarchRenderNode",
                                                                                std::move(passes)));
        m_pass = pass;
    }

    std::optional<RayMarchSettings> RayMarchControls::GetSettings() const
    {
        if (const auto pass = m_pass.lock()) {
            return RayMarchSettings{pass->GetCloudCover(), pass->GetCloudDensity(), pass->GetDebugMode() > 0.5f};
        }
        return std::nullopt;
    }

    void RayMarchControls::SetSettings(const RayMarchSettings& settings) const
    {
        if (const auto pass = m_pass.lock()) {
            pass->SetCloudCover(settings.cloudCover);
            pass->SetCloudDensity(settings.cloudDensity);
            pass->SetDebugMode(settings.distanceHeatmap ? 1.0f : 0.0f);
        }
    }

    std::vector<ApplicationCore::RenderPassType> ApplicationCore::GetRenderPassSequence() const
    {
        if (!m_renderer) {
            return {};
        }
        return m_renderer->GetRenderPassSequence();
    }

    void ApplicationCore::SetRenderPassSequence(const std::vector<RenderPassType>& sequence)
    {
        if (!m_renderer) {
            return;
        }
        m_renderer->SetRenderPassSequence(sequence);
    }

    bool ApplicationCore::AddRenderNode(const std::shared_ptr<IRenderNode>& renderNode)
    {
        if (!m_renderer) {
            return false;
        }
        return m_renderer->AddNode(renderNode).IsValid();
    }

    void ApplicationCore::SetRenderNodePreset(const std::shared_ptr<IRenderNode>& renderNode)
    {
        if (!m_renderer) {
            return;
        }
        m_renderer->SetRenderNodePreset(renderNode);
    }

    void ApplicationCore::UseDefaultRenderNodePreset()
    {
        if (!m_renderer) {
            return;
        }
        m_renderer->UseDefaultRenderNodePreset();
    }

    void ApplicationCore::UseToonRenderNodePreset()
    {
        if (!m_renderer) {
            return;
        }
        m_renderer->UseToonRenderNodePreset();
    }

    Renderer::Effects::ToonSettings ApplicationCore::GetToonSettings() const
    {
        return m_renderer->GetToonSettings();
    }

    void ApplicationCore::SetToonSettings(const Renderer::Effects::ToonSettings& settings)
    {
        m_renderer->SetToonSettings(settings);
    }

    void ApplicationCore::SetToonHeadFrame(const float center[3], const float forward[3], const float right[3],
                                           const float up[3])
    {
        if (!m_renderer) {
            return;
        }
        auto face = m_renderer->GetToonFaceSettings();
        auto hair = m_renderer->GetToonHairSettings();
        auto head = m_renderer->GetToonHeadNormalSettings();
        for (int i = 0; i < 3; ++i) {
            face.forward[i] = forward[i];
            face.right[i] = right[i];
            hair.up[i] = up[i];
            head.center[i] = center[i];
        }
        m_renderer->SetToonFaceSettings(face);
        m_renderer->SetToonHairSettings(hair);
        m_renderer->SetToonHeadNormalSettings(head);
    }

    Renderer::Effects::WatercolorSettings ApplicationCore::GetWatercolorSettings() const
    {
        return m_renderer->GetWatercolorSettings();
    }

    void ApplicationCore::SetWatercolorSettings(const Renderer::Effects::WatercolorSettings& settings)
    {
        m_renderer->SetWatercolorSettings(settings);
    }

    Renderer::Effects::StylizedPbrSettings ApplicationCore::GetStylizedPbrSettings() const
    {
        return m_renderer->GetStylizedPbrSettings();
    }

    void ApplicationCore::SetStylizedPbrSettings(const Renderer::Effects::StylizedPbrSettings& settings)
    {
        m_renderer->SetStylizedPbrSettings(settings);
    }

    Renderer::Effects::ColorGradingSettings ApplicationCore::GetColorGradingSettings() const
    {
        return m_renderer->GetColorGradingSettings();
    }

    void ApplicationCore::SetColorGradingSettings(const Renderer::Effects::ColorGradingSettings& settings)
    {
        m_renderer->SetColorGradingSettings(settings);
    }

    Renderer::Effects::SkyGradientSettings ApplicationCore::GetSkyGradientSettings() const
    {
        return m_renderer->GetSkyGradientSettings();
    }

    void ApplicationCore::SetSkyGradientSettings(const Renderer::Effects::SkyGradientSettings& settings)
    {
        m_renderer->SetSkyGradientSettings(settings);
    }

    bool ApplicationCore::AddRenderPass(const std::shared_ptr<IRenderPass>& renderPass)
    {
        if (!m_renderer) {
            return false;
        }
        return m_renderer->AddPass(renderPass).IsValid();
    }

    bool ApplicationCore::AddRenderPassBefore(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass)
    {
        if (!m_renderer) {
            return false;
        }
        return m_renderer->AddPassBefore(targetTag, renderPass).IsValid();
    }

    bool ApplicationCore::AddRenderPassAfter(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass)
    {
        if (!m_renderer) {
            return false;
        }
        return m_renderer->AddPassAfter(targetTag, renderPass).IsValid();
    }

    bool ApplicationCore::ReplaceRenderPass(std::string_view targetTag, const std::shared_ptr<IRenderPass>& renderPass)
    {
        if (!m_renderer) {
            return false;
        }
        return m_renderer->ReplacePass(targetTag, renderPass);
    }

    void ApplicationCore::ClearRenderPasses()
    {
        if (!m_renderer) {
            return;
        }
        m_renderer->ClearPasses();
    }

} // namespace SasamiEngine::Application
