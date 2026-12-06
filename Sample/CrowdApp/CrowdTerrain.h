#pragma once

#include "Application/RenderTypes/Meshes.h"

#include <cstdint>
#include <vector>

namespace SasamiEngine::Sample::Crowd
{
    // CrowdApp's ground: a square height field of fractal value noise (no image asset), drawn as
    // one grid mesh and shared with the crowd VS (CrowdSystem::SetHeightField) and the foliage
    // placement. Samples are row-major, row 0 at minZ. Each cell is split along the
    // (x+1, z)-(x, z+1) diagonal like the mesh, and HeightAt interpolates on that triangle, so a
    // point placed with HeightAt lies on the drawn surface.
    class CrowdTerrain
    {
    public:
        // `resolution` samples per side (>= 2) over [-size/2, size/2]^2. Heights span about
        // [0, amplitude] and are shifted so the centre sample sits at 0.
        void Generate(uint32_t resolution, float size, float amplitude, uint32_t seed);

        float HeightAt(float x, float z) const;
        // Unit normal (y >= 0) of the triangle under (x, z).
        void NormalAt(float x, float z, float outNormal[3]) const;
        bool Contains(float x, float z) const;

        Mesh BuildMesh() const;

        const std::vector<float>& Heights() const { return m_heights; }
        uint32_t Resolution() const { return m_resolution; }
        float MinX() const { return m_minX; }
        float MinZ() const { return m_minZ; }
        float CellSize() const { return m_cellSize; }
        float Size() const { return m_cellSize * static_cast<float>(m_resolution - 1); }
        float MinHeight() const { return m_minHeight; }
        float MaxHeight() const { return m_maxHeight; }

    private:
        float At(uint32_t x, uint32_t z) const { return m_heights[static_cast<size_t>(z) * m_resolution + x]; }
        // Cell index and the fractions inside it, clamped to the grid.
        void Locate(float x, float z, uint32_t& cx, uint32_t& cz, float& fx, float& fz) const;

        std::vector<float> m_heights;
        uint32_t m_resolution = 0;
        float m_minX = 0.0f;
        float m_minZ = 0.0f;
        float m_cellSize = 1.0f;
        float m_minHeight = 0.0f;
        float m_maxHeight = 0.0f;
    };
}
