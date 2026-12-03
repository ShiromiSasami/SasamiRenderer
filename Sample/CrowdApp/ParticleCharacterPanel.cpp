#include "ParticleCharacterPanel.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"
#include "Common/Simulation/MolecularForce.h"

#include "ApplicationCore.h"
#include "Application/Debug/ParticleCharacterOverlay.h"
#include "Common/Tools/DebugOutput.h"
#include "UI/UIVolume.h"
#include "imgui.h"

#include <string>
#include "Application/UI/UIParts.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIText.h"

namespace SasamiEngine::Sample::Crowd
{
    void ParticleCharacterPanel::Draw(ApplicationCore& app)
    {
        UI::TextDisabled("Fox surface as molecular particles (CPU, no depth test). Same as pchar.view.");
        Application::Debug::ParticleCharacterOverlay& pchar = Tools::GetDebugOverlays(app).GetParticleCharacterOverlay();
        UI::SliderInt("Particles", &m_count, 1000, 50000);
        if (!pchar.IsRunning()) {
            if (UI::Button("Show Particle Fox")) {
                Application::Debug::ParticleCharacterViewSettings view;
                view.count = static_cast<uint32_t>(m_count);
                view.cycle = m_cycle;
                DebugLog(("[CrowdApp] pchar.view " + pchar.Start(app, view) + "\n").c_str());
            }
        } else {
            if (UI::Button("Hide")) {
                pchar.Stop();
            }
            ImGui::SameLine();
            if (UI::Button(pchar.BondGoal() < 0.5f ? "Re-form" : "Release")) {
                pchar.SetBondGoal(pchar.BondGoal() < 0.5f ? 1.0f : 0.0f);
            }
            int force = static_cast<int>(pchar.Force());
            if (UI::Combo("Release Mode", &force, "Scatter\0Swirl\0Melt\0Wind\0")) {
                pchar.SetForce(static_cast<Common::Simulation::MolecularForce>(force));
            }
            // Stage 5b: left clicks in the view break off the part under the cursor (pchar.hit click 1).
            bool clickHit = pchar.ClickToHit();
            if (UI::Checkbox("Click to hit", &clickHit)) {
                pchar.SetClickToHit(clickHit);
            }
            if (clickHit) {
                Application::Debug::ParticleCharacterOverlay::ClickHitSettings& hit = pchar.ClickHit();
                UI::Volume("Hit Radius (m)", &hit.radius, 0.05f, 1.0f);
                UI::Volume("Hit Impulse (m/s)", &hit.impulse, 0.0f, 8.0f);
                UI::Volume("Regrow (s, 0=never)", &hit.regrow, 0.0f, 8.0f);
                if (!pchar.LastClickMessage().empty()) {
                    UI::TextDisabled("%s", pchar.LastClickMessage().c_str());
                }
            }
        }
        if (UI::Volume("Auto Cycle (s, 0=off)", &m_cycle, 0.0f, 8.0f) && pchar.IsRunning()) {
            pchar.SetCycle(m_cycle);
        }
    }
}
