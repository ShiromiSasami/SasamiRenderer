#include "Application/Debug/SmokeLookControls.h"
#include "Renderer/Fluid/SmokeVolumeSim.h"

#include <algorithm>

namespace SasamiEngine::Application::Debug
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
    }
}
