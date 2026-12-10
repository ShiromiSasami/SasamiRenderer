#pragma once

// Renderer simulation types re-exported for Sample code (see Graphics.h).
#include "Renderer/Simulation/DynamicWindSources.h"
#include "Renderer/Simulation/MolecularForce.h"
#include "Renderer/Simulation/StaggeredVelocityGrid.h"
#include "Renderer/Simulation/VoxelGridDesc.h"

namespace SasamiEngine::inline Application::Simulation
{
    using Renderer::Simulation::DynamicWindSource;
    using Renderer::Simulation::DynamicWindSources;
    using Renderer::Simulation::MolecularForce;
    using Renderer::Simulation::StaggeredVelocityGrid;
    using Renderer::Simulation::VoxelGridDesc;
}
