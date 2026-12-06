#pragma once

#include "Application/Placement/RuleScatter.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Sample::Crowd
{
    using Application::Placement::PlacementPoint;

    struct FoliageSpeciesSpacing
    {
        float minDistance = 1.0f; // to any kept point of any species; a pair needs max of the two
        float weight = 1.0f;      // relative share of the Poisson points first given to this species
    };

    // Multi-species foliage from one Poisson-disk set (CrowdApp only; scene.place stays one model per
    // call). The caller samples the points with radius = the smallest minDistance. Each point is
    // given a species by weight (PlacementRandom, one draw per point), then species are kept in
    // order of decreasing minDistance, the way UE Procedural Foliage lets larger types claim space
    // first: a point survives when every point kept so far is at least max(its minDistance, the
    // other's) away. Returns the kept points per species (index = species). Deterministic for a
    // given (points, species, seed).
    std::vector<std::vector<PlacementPoint>> AssignFoliageSpecies(const std::vector<PlacementPoint>& points,
                                                                  const std::vector<FoliageSpeciesSpacing>& species,
                                                                  uint32_t seed);

    // Pairwise spacing, determinism and that every weighted species gets points, plus CrowdTerrain's
    // interpolation (exact at the samples, continuous across the cell diagonal). Returns the number of
    // passed checks; `failed` lists the failed ones (empty = all passed).
    int RunFoliageSelfTest(std::string& failed);
}
