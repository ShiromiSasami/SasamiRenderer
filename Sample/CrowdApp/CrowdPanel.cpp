#include "CrowdPanel.h"
#include "CrowdTerrain.h"

#include "ApplicationCore.h"
#include "Application/Crowd/CrowdControls.h"
#include "UI/UIVolume.h"
#include "imgui.h"

#include <sstream>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"

namespace SasamiEngine::Sample::Crowd
{

    void CrowdPanel::Configure(uint32_t initialCount, float halfExtent, const CrowdTerrain* terrain)
    {
        m_terrain = terrain;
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
        if (!Application::Crowd::CrowdControls(app).IsInitialized()) {
            return;
        }
        m_spawnPending = false;
        std::string error;
        if (m_terrain && !UploadGround(app, true, error)) {
            m_lastResult = "ERR ground: " + error;
        }
        Respawn(app);
    }

    bool CrowdPanel::UploadGround(ApplicationCore& app, bool onTerrain, std::string& error)
    {
        const bool use = onTerrain && m_terrain && m_terrain->Resolution() >= 2;
        if (!Application::Crowd::CrowdControls(app).SetGroundHeightField(
                use ? m_terrain->Heights().data() : nullptr, use ? m_terrain->Resolution() : 0,
                use ? m_terrain->MinX() : 0.0f, use ? m_terrain->MinZ() : 0.0f, use ? m_terrain->CellSize() : 1.0f,
                error)) {
            return false;
        }
        m_onTerrain = use;
        return true;
    }

    std::string CrowdPanel::TerrainCommand(ApplicationCore& app, const std::vector<std::string>& args)
    {
        constexpr const char* USAGE = "ERR usage: crowdapp.terrain [crowd=0|1]";
        if (!m_terrain) {
            return "ERR no terrain";
        }
        if (args.size() > 1 || (args.size() == 1 && args[0] != "crowd=0" && args[0] != "crowd=1")) {
            return USAGE;
        }
        if (args.size() == 1) {
            if (!Application::Crowd::CrowdControls(app).IsInitialized()) {
                return "ERR crowd system not initialized";
            }
            std::string error;
            if (!UploadGround(app, args[0] == "crowd=1", error)) {
                return "ERR " + error;
            }
        }
        std::ostringstream out;
        out << "OK resolution=" << m_terrain->Resolution() << " cell=" << m_terrain->CellSize()
            << " minY=" << m_terrain->MinHeight() << " maxY=" << m_terrain->MaxHeight()
            << " crowd=" << (m_onTerrain ? 1 : 0);
        return out.str();
    }

    bool CrowdPanel::Respawn(ApplicationCore& app)
    {
        Application::Crowd::CrowdControls crowd(app);
        std::string error;
        if (!crowd.SpawnFoxes(static_cast<uint32_t>(m_count), m_halfExtent, static_cast<uint32_t>(m_seed), m_height, error)) {
            m_lastResult = "ERR " + error;
            return false;
        }
        m_lastResult = "OK agents=" + std::to_string(crowd.AgentCount());
        m_visibleText.clear();
        return true;
    }

    void CrowdPanel::Draw(ApplicationCore& app)
    {
        if (!app.IsRendererReady()) {
            UI::TextDisabled("Renderer not ready.");
            return;
        }
        Application::Crowd::CrowdControls crowd(app);
        if (!crowd.IsInitialized()) {
            UI::TextDisabled("Crowd system not initialized (DX12 only).");
            return;
        }

        UI::Text("Agents: %u", crowd.AgentCount());
        UI::TextDisabled("Fox VAT crowd, one DrawIndexedIndirect per LOD. Same as crowd.spawn.");
        UI::SliderInt("Count", &m_count, 0, 200000);
        UI::Volume("Half Extent (m)", &m_halfExtent, 2.0f, 200.0f, "%.1f");
        UI::Volume("Height (m)", &m_height, 0.2f, 4.0f);
        UI::InputInt("Seed", &m_seed);
        if (UI::Button("Spawn")) {
            Respawn(app);
        }
        ImGui::SameLine();
        if (UI::Button("Clear")) {
            const int keep = m_count;
            m_count = 0;
            Respawn(app);
            m_count = keep;
        }
        if (!m_lastResult.empty()) {
            UI::TextDisabled("%s", m_lastResult.c_str());
        }

        UI::Separator();
        int mode = static_cast<int>(crowd.GetUpdateMode());
        if (UI::Combo("Update", &mode, "Off\0CPU\0GPU\0")) {
            std::string error;
            if (!crowd.SetUpdateMode(static_cast<Application::Crowd::UpdateMode>(mode), error)) {
                m_lastResult = "ERR " + error;
            }
        }

        auto cull = crowd.GetCullSettings();
        UI::Checkbox("GPU Cull", &cull.enabled);
        ImGui::SameLine();
        UI::Checkbox("Frustum", &cull.frustum);
        UI::Volume("LOD1 Distance", &cull.lodDistance[0], 1.0f, 200.0f, "%.1f");
        UI::Volume("LOD2 Distance", &cull.lodDistance[1], 1.0f, 400.0f, "%.1f");
        if (cull.lodDistance[1] < cull.lodDistance[0]) {
            cull.lodDistance[1] = cull.lodDistance[0];
        }
        UI::SliderInt("Force LOD (-1 auto)", &cull.forceLod, -1, 2);

        crowd.SetCullSettings(cull);

        if (auto shadows = crowd.GetCastShadows()) {
            if (UI::Checkbox("Cast Shadows", &*shadows)) {
                crowd.SetCastShadows(*shadows);
            }
        }

        // ReadVisibleCounts waits for the GPU, so it runs on request only.
        if (crowd.CanReadVisibleCounts() && UI::Button("Read Visible Counts")) {
            std::string error;
            std::ostringstream out;
            const auto counts = crowd.ReadVisibleCounts(error);
            if (!counts.empty()) {
                uint64_t total = 0;
                for (size_t i = 0; i < counts.size(); ++i) {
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
            UI::TextDisabled("%s", m_visibleText.c_str());
        }
    }
}
