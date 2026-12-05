#pragma once

#include "Application/RenderTypes/Meshes.h"

#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    // A rock in the surf: an ellipsoid whose lower part is buried in the sea bed.
    struct CinemaRock
    {
        float center[3];
        float radii[3];
    };

    // Rocks along the waterline in front of the side camera, for waves to break on (stage 4b).
    std::vector<CinemaRock> MakeCinemaRocks();

    // Approximate signed distance to the nearest rock, (|p / r| - 1) * min(r) (exact for spheres, a bound-ish
    // estimate for ellipsoids), and the outward unit normal of that rock at p. Returns a large value when
    // there are no rocks.
    float RockDistance(const std::vector<CinemaRock>& rocks, const float p[3], float outNormal[3]);

    // All rocks as one lit mesh (latitude/longitude ellipsoids, dark wet-stone vertex colour).
    Mesh BuildCinemaRockMesh(const std::vector<CinemaRock>& rocks);
}
