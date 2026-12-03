#pragma once

#include "Renderer/ParticleCharacter/SurfaceSampleSet.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::Renderer::ParticleCharacter
{
    struct SampleEliminationStats
    {
        uint32_t candidates = 0;
        uint32_t kept = 0;
        float    radiusMax = 0.0f;   // r_max of the target count on the sampled area (model units)
        double   eliminateMs = 0.0;
    };

    // Weighted sample elimination (Yuksel 2015, "Sample Elimination for Generating Poisson Disk Sample
    // Sets", Eurographics; constants as in the paper and its reference code cySampleElim): every candidate
    // gets the weight sum_j (1 - d_ij / (2 r_max))^8 over neighbours closer than 2 r_max, where d_ij is
    // clamped below by 2 r_min = 2 r_max (1 - (N/M)^1.5) 0.65 (weight limiting), and the heaviest
    // candidate is removed until `targetCount` remain. r_max = sqrt(A / (2 sqrt(3) N)) is the densest
    // packing radius on area A (the paper's 2D bound, used here for a surface). Distances are Euclidean
    // in the bind pose (`positions`: candidates.vertexCount stride-3 floats), not geodesic. Ties remove
    // the lower index, so the result is deterministic. The kept samples stay in candidate order.
    // Fails when targetCount is 0 or not below the candidate count.
    bool EliminateSamples(const SurfaceSampleSet& candidates, const float* positions, uint32_t targetCount,
                          SurfaceSampleSet& out, SampleEliminationStats& stats, std::string& error);

    // Mean and minimum Euclidean nearest-neighbour distance of the samples in the bind pose
    // (positions as for EliminateSamples). Brute force over a uniform grid of cell `cell`.
    void NearestNeighbourStats(const SurfaceSampleSet& set, const float* positions, float cell,
                               float& outMean, float& outMin);
}

namespace SasamiEngine { using namespace Renderer; }
