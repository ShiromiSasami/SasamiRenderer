#pragma once

#include <cstdint>

namespace SasamiEngine::inline Renderer::Simulation
{
    enum class MolecularForce : uint8_t
    {
        Scatter,  // released particles fly out along their surface normal, with gravity
        Swirl,    // released particles orbit the vertical axis through `centre` and rise
        Melt,     // released particles fall and pool on the floor
        Wind,     // released particles relax to a sampled air velocity (Step's `wind`), with a little gravity
    };
}
