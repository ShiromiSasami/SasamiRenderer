#pragma once

#include "FlipWaterSolver.h"
#include "Application/RenderTypes/Meshes.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Sample::Wave
{
    struct RockFoamSettings
    {
        bool enabled = true;
        float range = 1.6f;          // m, proximity falls from 1 at the rock's waterline outline to 0 at this distance
        float heightScale = 0.35f;   // m, crest height above rest that gives a full source (with J = 1)
        float injectRate = 4.0f;     // foam per second at a full source
        float diffusion = 0.25f;     // m^2/s, blur of the buffer (explicit 5-point Laplacian)
        float decay = 2.5f;          // s, foam *= exp(-dt / decay)
    };

    struct RockFoamStats
    {
        uint32_t cells = 0;
        uint32_t foamCells = 0;      // foam > 0.5
        float maxFoam = 0.0f;
        float meanFoam = 0.0f;
        float updateMs = 0.0f;
    };

    // Horizontal distance (m) from (x, z) to the outline of the rock cut at height y; negative inside.
    // The ellipse distance is the cheap (|p / r| - 1) * min(r) approximation (exact along the shorter axis).
    float RockWaterlineDistance(const FlipRock& rock, float x, float y, float z);

    // Foam around rocks on the Gerstner sea, kept in a grid that persists between frames, after the foam
    // buffer of Sea of Thieves (SIGGRAPH 2018 Talks: foam is injected into a top-down buffer, then blurred
    // and faded every frame). Here the grid is the ocean's vertex grid (one cell per vertex, CPU), and the
    // source is our own: rock proximity squared times clamp(height / heightScale + (1 - J), 0, 1), so foam
    // builds where a crest or a compressed (J < 1) patch reaches a rock and still water stays clear.
    class RockFoamBuffer
    {
    public:
        // mesh: side x side vertices (row-major, as OceanSurfaceMesh), jacobian the matching per-vertex J.
        // A size change resets the buffer. dt <= 0 leaves it as it is.
        void Update(const Mesh& mesh, const std::vector<float>& jacobian, uint32_t side, float cellSize,
            const std::vector<FlipRock>& rocks, float dt);
        void Reset() { m_foam.clear(); m_stats = {}; }

        const std::vector<float>& Foam() const { return m_foam; }
        const RockFoamStats& Stats() const { return m_stats; }
        const RockFoamSettings& Settings() const { return m_settings; }
        RockFoamSettings& MutableSettings() { return m_settings; }

        // "key=value ..." (on= range= height= inject= diffuse= decay=); returns "" or an error.
        std::string ApplySettings(const std::vector<std::string>& args);
        std::string StatusLine() const;

    private:
        RockFoamSettings m_settings;
        std::vector<float> m_foam;
        std::vector<float> m_scratch;
        RockFoamStats m_stats;
    };

    // Distance, still water (no foam), injection at a crest, blur spreading past the source, decay after the
    // source stops, dt = 0, and OceanSurfaceMesh::ApplyExtraFoam(0) reproducing the mesh's own colours.
    uint32_t RunRockFoamSelfTest(std::vector<std::string>* failures, uint32_t* total);
}
