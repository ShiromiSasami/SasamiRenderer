#pragma once

#include "SurfFoamParticles.h"
#include "Application/RenderTypes/Meshes.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Sample::Cinema
{
    // Fills FoamSpriteRenderPass's vertex layout from SurfFoamParticles: 4 vertices per grain with
    // position = centre, normal = (corner x, corner y, radius), color = (kind, opacity, density),
    // uv = (seed 0..1, age 0..1); seed = -1 when fizz is off (the shader then draws the 4b-2 sprite). Radius is the
    // kind's base radius * the grain's size jitter * its end-of-life fade; density is the number of grains
    // within kDensityRadius, normalised (drives the clump darkening that stands in for Akinci 2013's foam SSAO).
    // Neighbours come from a flat counting-sort cell table (one pass to count, one to scatter), counted in
    // ParallelFor chunks; each grain's count is independent of the others, so the result does not depend on
    // the chunking. ReferenceDensity keeps the old std::unordered_map grid for `cinema.surf spritecheck`.
    class SurfFoamSprites
    {
    public:
        void Configure(uint32_t capacity);
        void Update(const SurfFoamParticles& particles);
        const std::vector<Vertex>& Vertices() const { return m_vertices; }
        uint32_t Capacity() const { return m_capacity; }
        uint32_t Live() const { return m_live; }
        float LastMs() const { return m_lastMs; }
        float LastDensityMs() const { return m_lastDensityMs; }
        const std::vector<float>& Density() const { return m_density; }

        // Brute-force-equivalent density of the first `count` grains (the 4b-2 hash-map grid), for checks.
        static std::vector<float> ReferenceDensity(const SurfFoamParticles& particles, uint32_t count);

    private:
        void ComputeDensity(const std::vector<float>& x, uint32_t count);

        std::vector<Vertex> m_vertices;
        std::vector<float> m_density;
        std::vector<int32_t> m_cellCoord;     // 3 per grain
        std::vector<uint32_t> m_bucketOf;     // per grain
        std::vector<uint32_t> m_bucketStart;  // bucketCount + 1 prefix sums
        std::vector<uint32_t> m_sorted;       // grain indices grouped by bucket
        float m_lastDensityMs = 0.0f;
        uint32_t m_capacity = 0;
        uint32_t m_live = 0;
        float m_lastMs = 0.0f;
    };
}
