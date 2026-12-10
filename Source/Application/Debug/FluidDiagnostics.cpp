#include "Application/Debug/FluidDiagnostics.h"
#include "Application/Internal/RendererAccess.h"
#include "Application/ApplicationCore.h"
#include "Application/Debug/SmokeLookControls.h"
#include "Application/UI/UIVolume.h"
#include "Application/UI/UIIntVolume.h"
#include "Application/UI/UIButton.h"
#include "Application/UI/UIParts.h"
#include "Application/UI/UIText.h"
#include "Application/UI/UILayout.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Passes/Fluid/FluidDebugParticlesRenderPass.h"

namespace SasamiEngine::inline Application::Debug
{
    void DrawFluidDebugParticles(Runtime::ApplicationCore& app)
    {
        // One sphere per heightfield cell at its simulated height, coloured by vertical velocity
        // or height (same settings as the fluid.debugparticles command).
        UI::Separator();
        RenderEngine& renderer = Internal::RendererAccess::Get(app);
        Renderer::FluidDebugParticlesRenderPass* particles = renderer.GetFluidDebugParticlesRenderPass();
        if (!particles || !particles->IsInitialized()) {
            UI::TextDisabled("Debug particles unavailable (DX12 only).");
            return;
        }
        bool showParticles = renderer.GetFluidDebugParticlesEnabled();
        if (UI::Checkbox("Debug particles (cells)", &showParticles)) {
            renderer.SetFluidDebugParticlesEnabled(showParticles);
        }
        if (!showParticles) {
            return;
        }
        int mode = static_cast<int>(particles->GetColorMode());
        if (UI::Combo("Colour by", &mode, "Vertical velocity\0Height\0")) {
            particles->SetColorMode(static_cast<Renderer::FluidDebugParticlesRenderPass::ColorMode>(mode));
        }
        float radiusScale = particles->GetRadiusScale();
        if (UI::Volume("Particle size (cell)", &radiusScale, 0.05f, 1.0f)) {
            particles->SetRadiusScale(radiusScale);
        }
        float velocityRange = particles->GetVelocityRange();
        if (UI::Volume("Velocity range (m/s)", &velocityRange, 0.01f, 10.0f)) {
            particles->SetVelocityRange(velocityRange);
        }
        float heightRange = particles->GetHeightRange();
        if (UI::Volume("Height range (m)", &heightRange, 0.005f, 1.0f)) {
            particles->SetHeightRange(heightRange);
        }
        float heightScale = particles->GetHeightScale();
        if (UI::Volume("Height scale", &heightScale, 1.0f, 20.0f)) {
            particles->SetHeightScale(heightScale);
        }
        UI::TextDisabled("Blue = negative, white = 0, red = positive.");
    }

    void DrawSmokeLookSection(Application::Runtime::ApplicationCore& app)
    {
        auto& sim = Internal::RendererAccess::Get(app).GetSmokeSimMutable();
        // Size and density of the plume (Discord 2026-11-10: "the smoke is too thin"). Same rules as smoke.look.
        UI::SeparatorText("Size / density");
        float opacity = sim.GetRenderOpacity();
        if (UI::Volume("Opacity (x extinction)", &opacity, 0.1f, 20.0f, "%.2f", true)) {
            sim.SetRenderOpacity(opacity);
        }
        float density = sim.GetEmitterDensity();
        float velocity = sim.GetEmitterVelocity();
        bool strengthChanged = UI::Volume("Emit density (/s)", &density, 0.5f, 100.0f, "%.1f", true);
        strengthChanged |= UI::Volume("Emit up speed (m/s^2)", &velocity, 0.0f, 20.0f, "%.2f");
        if (strengthChanged) {
            sim.SetEmitterStrength(density, velocity);
        }
        float radius = sim.GetEmitterRadius();
        if (UI::Volume("Emitter radius (m)", &radius, 0.05f, 2.0f, "%.2f")) {
            sim.SetEmitter(sim.GetEmitterX(), sim.GetEmitterY(), sim.GetEmitterZ(), radius);
        }
        float dissipation = sim.GetDissipation();
        if (UI::Volume("Dissipation (/s, lower = lasts longer)", &dissipation, 0.0f, 2.0f, "%.3f")) {
            sim.SetDissipation(dissipation);
        }
        float buoyancy = sim.GetBuoyancy();
        if (UI::Volume("Buoyancy (density mode)", &buoyancy, 0.0f, 30.0f, "%.2f")) {
            sim.SetBuoyancy(buoyancy);
        }

        float boxSize = GetSmokeBoxSize(sim);
        int cells = static_cast<int>(sim.GetCountX());
        bool boxChanged = UI::Volume("Box size (m, clears smoke)", &boxSize, 1.0f, 40.0f, "%.2f", true);
        boxChanged |= UI::IntVolume("Cells per axis (clears smoke)", &cells, 16,
                                    static_cast<int>(Renderer::SmokeVolumeSim::kMaxDimension));
        if (boxChanged) {
            SetSmokeBox(sim, boxSize, static_cast<unsigned>(cells));
        }
        UI::TextDisabled("Box keeps its xz centre and floor. The emitter stays where it is (smoke.emitter).");
        if (UI::Button("Reset size / density")) {
            ResetSmokeLook(sim);
        }
        // Heavy fog that sinks and crawls over the floor (smoke.look fog). Reset turns it back into smoke.
        if (UI::Button("Ground fog preset")) {
            ApplyGroundFogPreset(sim);
        }
        float fogLook = sim.GetRenderFogLook();
        if (UI::Volume("Fog look (0 smoke, 1 white fog)", &fogLook, 0.0f, 1.0f, "%.2f")) {
            sim.SetRenderFogLook(fogLook);
        }
    }
}
