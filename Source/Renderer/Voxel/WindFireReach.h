#pragma once

#include "Renderer/Voxel/WindVelocityField.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::inline Renderer::Voxel
{
    class WindEmitterSet;
    class WindFireSpread;

    // How far a WindFireSpread fire got from each ignition point, split by the direction of a reference
    // wind, and what wind its cells actually saw (6a-5d). Every Burning and Burnt cell is assigned to its
    // nearest source (like MeasureWindSourceDrift). Distances are in metres, from the source point to the
    // cell's SurfacePoint; the horizontal ones use the xz part of the reference wind as "downwind".
    // The local wind is sampled where WindFireSpread::Tick samples it (WindSamplePoint), now. It equals the
    // V that went into p = p0 exp(c1 V) exp(V c2 (cos - 1)) only for a steady field (projected, turb 0, no
    // run-time wind sources, no window swap since ignition). Cells outside the field are not sampled (the
    // CA treats them as calm). Distances are from the source point, not from the cell Ignite picked.
    struct FireReachStats
    {
        uint32_t cells = 0;
        float downwind = 0.0f;      // max offset along the reference wind
        float upwind = 0.0f;        // max offset against it
        float side = 0.0f;          // max |offset| across it
        float rise = 0.0f;          // max height above the source
        float drop = 0.0f;          // max depth below the source
        // Cells whose horizontal offset points within 60 deg of downwind / of upwind / elsewhere; cells
        // within half a voxel (horizontally) of the source are in none of them.
        uint32_t downCells = 0;
        uint32_t upCells = 0;
        uint32_t sideCells = 0;

        // Local wind at the cells inside the field (`sampled` of `cells`).
        uint32_t sampled = 0;
        float speedMean = 0.0f;
        float speedMin = 0.0f;
        float speedP10 = 0.0f;
        float speedP50 = 0.0f;
        float speedP90 = 0.0f;
        float speedMax = 0.0f;
        uint32_t calmCells = 0;     // speed < FIRE_REACH_CALM_SPEED
        // Horizontal cosine between the local wind and the reference, over the sampled cells that are not
        // calm: mean, and how many point against the reference (cos < 0, flow turned back by walls).
        float meanLocalCos = 0.0f;
        uint32_t againstCells = 0;
    };

    constexpr float FIRE_REACH_CALM_SPEED = 0.5f;   // m/s

    // referenceWind: only its xz direction is used; +x when it has no horizontal part.
    std::vector<FireReachStats> MeasureFireReach(const WindFireSpread& fire, const WindEmitterSet& sources,
                                                 const float referenceWind[3], const IWindVelocityField& wind);
}
