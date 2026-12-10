#pragma once

#include <string>

namespace SasamiEngine::inline Renderer::Clouds
{
    // Checks the voxel cloud CPU reference: noise range / wrap, the up-rez rule (0 at profile 0,
    // 1 at profile 1, monotone in the profile), the synthetic cumulus (flat base, SDF signs), zero
    // density wherever sdf >= outset, and that space skipping leaves a small render bit-identical
    // while evaluating fewer lattice points. Returns a one-line report.
    bool RunVoxelCloudSelfTest(std::string& outReport);
}
