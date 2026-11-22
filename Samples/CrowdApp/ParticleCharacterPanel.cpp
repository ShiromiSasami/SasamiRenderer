#include "ParticleCharacterPanel.h"

#include "ApplicationCore.h"
#include "AppFramework/Debug/ParticleCharacterOverlay.h"
#include "Foundation/Tools/DebugOutput.h"
#include "UI/UIVolume.h"
#include "imgui.h"

#include <string>

namespace SasamiEngine::Sample::Crowd
{
    void ParticleCharacterPanel::Draw(ApplicationCore& app)
    {
        ImGui::TextDisabled("Fox surface as molecular particles (CPU, no depth test). Same as pchar.view.");
        App::Debug::ParticleCharacterOverlay& pchar = app.GetParticleCharacterOverlay();
        ImGui::SliderInt("Particles", &m_count, 1000, 50000);
        if (!pchar.IsRunning()) {
            if (ImGui::Button("Show Particle Fox")) {
                App::Debug::ParticleCharacterViewSettings view;
                view.count = static_cast<uint32_t>(m_count);
                view.cycle = m_cycle;
                DebugLog(("[CrowdApp] pchar.view " + pchar.Start(app, view) + "\n").c_str());
            }
        } else {
            if (ImGui::Button("Hide")) {
                pchar.Stop();
            }
            ImGui::SameLine();
            if (ImGui::Button(pchar.BondGoal() < 0.5f ? "Re-form" : "Release")) {
                pchar.SetBondGoal(pchar.BondGoal() < 0.5f ? 1.0f : 0.0f);
            }
            int force = static_cast<int>(pchar.Force());
            if (ImGui::Combo("Release Mode", &force, "Scatter\0Swirl\0Melt\0Wind\0")) {
                pchar.SetForce(static_cast<Render::ParticleCharacter::MolecularForce>(force));
            }
        }
        if (UI::Volume("Auto Cycle (s, 0=off)", &m_cycle, 0.0f, 8.0f) && pchar.IsRunning()) {
            pchar.SetCycle(m_cycle);
        }
    }
}
