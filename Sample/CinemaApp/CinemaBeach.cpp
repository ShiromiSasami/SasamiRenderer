#include "CinemaBeach.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::Sample::Cinema
{
    float CinemaSeaBedHeight(float x, float z)
    {
        const float slope = -4.5f + 0.25f * x + 0.5f * std::sin(0.17f * z) + 0.25f * std::sin(0.41f * z + 1.3f);
        // The dry beach is capped so it does not climb forever over a large grid.
        if (slope >= -6.0f)
        {
            return (std::min)(slope, 2.5f);
        }
        // Offshore (2026-11-11): past the 6 m shelf the bed drops 1 m per metre to 80 m, so the far sea is deep
        // enough for the in-water scattering to turn it dark. Before, the bed stayed flat at -6 m.
        return (std::max)(-6.0f + 4.0f * (slope + 6.0f), -80.0f);
    }

    Mesh BuildCinemaBeachMesh(float size, uint32_t resolution)
    {
        const uint32_t n = (std::max)(resolution, 2u);
        const uint32_t side = n + 1;
        const float step = size / static_cast<float>(n);
        const float origin = -0.5f * size;
        const float h = 0.05f;

        Mesh mesh;
        mesh.vertices.assign(side * side, Vertex{});
        mesh.indices.clear();
        for (uint32_t zi = 0; zi < side; ++zi) {
            for (uint32_t xi = 0; xi < side; ++xi) {
                const float x = origin + step * xi;
                const float z = origin + step * zi;
                Vertex& v = mesh.vertices[zi * side + xi];
                v.position[0] = x;
                v.position[1] = CinemaSeaBedHeight(x, z);
                v.position[2] = z;
                const float dx = (CinemaSeaBedHeight(x + h, z) - CinemaSeaBedHeight(x - h, z)) / (2.0f * h);
                const float dz = (CinemaSeaBedHeight(x, z + h) - CinemaSeaBedHeight(x, z - h)) / (2.0f * h);
                const float len = std::sqrt(dx * dx + 1.0f + dz * dz);
                v.normal[0] = -dx / len;
                v.normal[1] = 1.0f / len;
                v.normal[2] = -dz / len;
                // Wet sand below the waterline is darker.
                const float wet = v.position[1] < 0.1f ? 0.7f : 1.0f;
                v.color[0] = wet;
                v.color[1] = wet;
                v.color[2] = wet;
                v.color[3] = 1.0f;
                v.uv[0] = static_cast<float>(xi) / n;
                v.uv[1] = static_cast<float>(zi) / n;
            }
        }
        for (uint32_t z = 0; z < n; ++z) {
            for (uint32_t x = 0; x < n; ++x) {
                const uint32_t i0 = z * side + x;
                const uint32_t i1 = i0 + 1;
                const uint32_t i2 = i0 + side;
                const uint32_t i3 = i2 + 1;
                mesh.indices.insert(mesh.indices.end(), { i0, i2, i1, i1, i2, i3 });
            }
        }
        return mesh;
    }
}
