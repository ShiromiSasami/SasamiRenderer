#pragma once

#include "SurfFoamParticles.h"
#include "Application/RenderTypes/Meshes.h"

#include <cstdint>

namespace SasamiEngine::Sample::Cinema
{
    // Draws every SurfFoamParticles grain as a small octahedron (6 vertices, 8 triangles) in one mesh with
    // a fixed topology, like WaveApp's FlipDiffuseMesh, so each frame only the vertices change. Grain radius
    // = base radius of its kind * the particle's size jitter * its end-of-life fade. Unused slots collapse to
    // a point under the sea bed; two unindexed vertices hold the bounds (rock/shore area + spray headroom).
    class SurfFoamMesh
    {
    public:
        static constexpr uint32_t kMaxDrawn = 24000;

        void Configure(const float boundsMin[3], const float boundsMax[3]);
        void Update(const SurfFoamParticles& particles);
        const Mesh& GetMesh() const { return m_mesh; }
        uint32_t Drawn() const { return m_drawn; }
        // Vertices [0, DirtyVertexCount()) changed in the last Update (the written grains plus the slots that
        // were collapsed this time).
        size_t DirtyVertexCount() const { return m_dirtyVertices; }

    private:
        Mesh m_mesh;
        float m_hidden[3] = {};
        uint32_t m_drawn = 0;
        uint32_t m_previousDrawn = 0;
        size_t m_dirtyVertices = 0;
    };
}
