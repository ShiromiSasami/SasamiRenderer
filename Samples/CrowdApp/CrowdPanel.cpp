#include "CrowdPanel.h"

#include "ApplicationCore.h"
#include "AppFramework/Loader/CrowdVatAssetLoader.h"
#include "Renderer/Crowd/CrowdSystem.h"
#include "Renderer/Passes/Geometry/CrowdRenderPass.h"
#include "Renderer/Runtime/Renderer.h"
#include "UI/UIVolume.h"
#include "imgui.h"

#include <sstream>

namespace SasamiEngine::Sample::Crowd
{
    using Render::Crowd::CrowdSystem;
    using Render::Crowd::CrowdUpdateMode;

    void CrowdPanel::Configure(uint32_t initialCount, float halfExtent)
    {
        m_count = static_cast<int>(initialCount);
        m_halfExtent = halfExtent;
        m_spawnPending = initialCount > 0;
    }

    void CrowdPanel::Tick(ApplicationCore& app)
    {
        if (!m_spawnPending || !app.IsRendererReady()) {
            return;
        }
        // The crowd system initializes during boot, after the renderer reports ready; it never
        // does on non-DX12 backends, where the spawn simply stays pending.
        if (!app.GetRenderer().GetCrowdSystem().IsInitialized()) {
            return;
        }
        m_spawnPending = false;
        Respawn(app);
    }

    bool CrowdPanel::Respawn(ApplicationCore& app)
    {
        Render::Renderer& renderer = app.GetRenderer();
        CrowdSystem& crowd = renderer.GetCrowdSystem();
        std::string error;
        if (!crowd.HasAsset() &&
            !App::LoadCrowdVatAsset(crowd, App::CROWD_FOX_MODEL_PATH, Render::Crowd::VatMode::Vertex, 30.0f, error)) {
            m_lastResult = "ERR " + error;
            return false;
        }
        crowd.SetTargetHeight(m_height);
        if (!crowd.Spawn(static_cast<uint32_t>(m_count), m_halfExtent, static_cast<uint32_t>(m_seed), error)) {
            m_lastResult = "ERR spawn: " + error;
            return false;
        }
        renderer.SetCrowdEnabled(m_count > 0);
        m_lastResult = "OK agents=" + std::to_string(crowd.AgentCount());
        m_visibleText.clear();
        return true;
    }

    void CrowdPanel::Draw(ApplicationCore& app)
    {
        if (!app.IsRendererReady()) {
            ImGui::TextDisabled("Renderer not ready.");
            return;
        }
        Render::Renderer& renderer = app.GetRenderer();
        CrowdSystem& crowd = renderer.GetCrowdSystem();
        if (!crowd.IsInitialized()) {
            ImGui::TextDisabled("Crowd system not initialized (DX12 only).");
            return;
        }

        ImGui::Text("Agents: %u", crowd.AgentCount());
        ImGui::TextDisabled("Fox VAT crowd, one DrawIndexedIndirect per LOD. Same as crowd.spawn.");
        ImGui::SliderInt("Count", &m_count, 0, 200000);
        UI::Volume("Half Extent (m)", &m_halfExtent, 2.0f, 200.0f, "%.1f");
        UI::Volume("Height (m)", &m_height, 0.2f, 4.0f);
        ImGui::InputInt("Seed", &m_seed);
        if (ImGui::Button("Spawn")) {
            Respawn(app);
        }
        ImGui::SameLine();
        if (ImGui::Button("Clear")) {
            const int keep = m_count;
            m_count = 0;
            Respawn(app);
            m_count = keep;
        }
        if (!m_lastResult.empty()) {
            ImGui::TextDisabled("%s", m_lastResult.c_str());
        }

        ImGui::Separator();
        int mode = static_cast<int>(crowd.GetUpdateMode());
        if (ImGui::Combo("Update", &mode, "Off\0CPU\0GPU\0")) {
            std::string error;
            if (!crowd.SetUpdateMode(static_cast<CrowdUpdateMode>(mode), error)) {
                m_lastResult = "ERR " + error;
            }
        }

        Render::Crowd::CrowdCullSettings& cull = crowd.CullSettings();
        ImGui::Checkbox("GPU Cull", &cull.enabled);
        ImGui::SameLine();
        ImGui::Checkbox("Frustum", &cull.frustum);
        UI::Volume("LOD1 Distance", &cull.lodDistance[0], 1.0f, 200.0f, "%.1f");
        UI::Volume("LOD2 Distance", &cull.lodDistance[1], 1.0f, 400.0f, "%.1f");
        if (cull.lodDistance[1] < cull.lodDistance[0]) {
            cull.lodDistance[1] = cull.lodDistance[0];
        }
        ImGui::SliderInt("Force LOD (-1 auto)", &cull.forceLod, -1, 2);

        if (Render::CrowdRenderPass* pass = renderer.GetCrowdRenderPass()) {
            bool shadows = pass->GetCastShadows();
            if (ImGui::Checkbox("Cast Shadows", &shadows)) {
                pass->SetCastShadows(shadows);
            }
        }

        // ReadVisibleCounts waits for the GPU, so it runs on request only.
        Render::Crowd::CrowdGpuCuller& culler = crowd.Culler();
        if (culler.IsInitialized() && culler.RecordedLodCount() > 0 && ImGui::Button("Read Visible Counts")) {
            uint32_t counts[CROWD_MAX_LODS] = {};
            std::string error;
            std::ostringstream out;
            if (culler.ReadVisibleCounts(counts, error)) {
                uint64_t total = 0;
                for (uint32_t i = 0; i < CROWD_MAX_LODS; ++i) {
                    out << "LOD" << i << " " << counts[i] << "  ";
                    total += counts[i];
                }
                out << "total " << total;
            } else {
                out << "ERR " << error;
            }
            m_visibleText = out.str();
        }
        if (!m_visibleText.empty()) {
            ImGui::TextDisabled("%s", m_visibleText.c_str());
        }
    }
}
