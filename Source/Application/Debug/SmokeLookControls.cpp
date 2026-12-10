#include "Application/Debug/SmokeLookControls.h"
#include "Renderer/Fluid/SmokeVolumeSim.h"

#include <algorithm>

namespace SasamiEngine::inline Application::Debug
{
    float GetSmokeBoxSize(const Renderer::SmokeVolumeSim& sim)
    {
        return static_cast<float>(sim.GetCountX()) * sim.GetCellSize();
    }

    void SetSmokeBox(Renderer::SmokeVolumeSim& sim, float size, unsigned cells)
    {
        cells = (std::clamp)(cells, 8u, Renderer::SmokeVolumeSim::kMaxDimension);
        size = (std::max)(size, 0.1f);

        // Centre of the current box in xz; the bottom stays on the same height.
        const float oldSizeX = static_cast<float>(sim.GetCountX()) * sim.GetCellSize();
        const float oldSizeZ = static_cast<float>(sim.GetCountZ()) * sim.GetCellSize();
        const float centreX = sim.GetOriginX() + 0.5f * oldSizeX;
        const float centreZ = sim.GetOriginZ() + 0.5f * oldSizeZ;

        sim.SetGridSize(cells, cells, cells);
        sim.SetCellSize(size / static_cast<float>(cells));
        sim.SetOrigin(centreX - 0.5f * size, sim.GetOriginY(), centreZ - 0.5f * size);
    }

    void ResetSmokeLook(Renderer::SmokeVolumeSim& sim)
    {
        using D = SmokeLookDefaults;
        sim.SetRenderOpacity(D::OPACITY);
        sim.SetEmitterStrength(D::EMITTER_DENSITY, D::EMITTER_VELOCITY);
        sim.SetEmitter(sim.GetEmitterX(), sim.GetEmitterY(), sim.GetEmitterZ(), D::EMITTER_RADIUS);
        sim.SetDissipation(D::DISSIPATION);
        sim.SetBuoyancy(D::BUOYANCY);
        SetSmokeBox(sim, D::BOX_SIZE, D::CELLS);

        const Renderer::SmokeVolumeSim::SmokeUpdateCBData simDefaults{};
        // The fog preset moved the source down to the floor; put it back at the default height above the box floor.
        sim.SetEmitter(sim.GetEmitterX(), sim.GetOriginY() + (simDefaults.emitterY - simDefaults.originY),
                       sim.GetEmitterZ(), D::EMITTER_RADIUS);
        sim.SetBuoyancyMode(Renderer::SmokeVolumeSim::BuoyancyMode::Density);
        sim.SetTemperatureParams(simDefaults.temperatureBuoyancy, simDefaults.densityWeight,
                                 simDefaults.emitterTemperature, simDefaults.coolingRate);
        sim.SetVorticity(simDefaults.vorticity);
        sim.SetRenderFogLook(0.0f);
    }

    void ApplyGroundFogPreset(Renderer::SmokeVolumeSim& sim)
    {
        SetSmokeBox(sim, 8.0f, SmokeLookDefaults::CELLS);
        sim.SetBuoyancyMode(Renderer::SmokeVolumeSim::BuoyancyMode::Temperature);
        // beta 0 and no emitted heat: the only vertical force is the density's own weight.
        sim.SetTemperatureParams(0.0f, 1.5f, 0.0f, Renderer::SmokeVolumeSim::SmokeUpdateCBData{}.coolingRate);
        sim.SetEmitterStrength(6.0f, 0.0f);
        // Box centre in xz (an emitter moved elsewhere could fall outside the new box), two cells above
        // the floor so the source sits inside the layer it feeds.
        const float half = 0.5f * GetSmokeBoxSize(sim);
        sim.SetEmitter(sim.GetOriginX() + half, sim.GetOriginY() + 2.0f * sim.GetCellSize(), sim.GetOriginZ() + half, 0.6f);
        // A box that already had this size is not cleared by SetSmokeBox; the old plume must not carry over.
        sim.ClearField();
        sim.SetDissipation(0.05f);
        sim.SetVorticity(1.0f);
        sim.SetRenderOpacity(0.8f);
        sim.SetRenderFogLook(1.0f);
    }
}
