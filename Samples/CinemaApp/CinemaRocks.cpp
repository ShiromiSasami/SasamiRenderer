#include "CinemaRocks.h"

#include "CinemaBeach.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::Sample::Cinema
{
    namespace
    {
        constexpr uint32_t kRings = 12;
        constexpr uint32_t kSegments = 20;
        constexpr float kPi = 3.14159265f;

        // Rock (x, z, radii, how far its top stands above the rest water level).
        struct RockPlacement
        {
            float x;
            float z;
            float radii[3];
            float top;
        };
        constexpr RockPlacement kPlacements[] = {
            { 15.0f, 2.0f, { 1.6f, 1.1f, 1.3f }, 0.9f },
            { 12.5f, 7.5f, { 2.2f, 1.4f, 1.7f }, 0.7f },
            { 16.5f, 11.0f, { 1.1f, 0.9f, 1.4f }, 0.6f },
            { 13.8f, 4.4f, { 0.7f, 0.6f, 0.8f }, 0.35f },
        };
    }

    std::vector<CinemaRock> MakeCinemaRocks()
    {
        std::vector<CinemaRock> rocks;
        for (const RockPlacement& p : kPlacements)
        {
            CinemaRock rock{};
            rock.center[0] = p.x;
            rock.center[1] = p.top - p.radii[1];
            rock.center[2] = p.z;
            std::copy(p.radii, p.radii + 3, rock.radii);
            rocks.push_back(rock);
        }
        return rocks;
    }

    float RockDistance(const std::vector<CinemaRock>& rocks, const float p[3], float outNormal[3])
    {
        float best = 1e9f;
        outNormal[0] = 0.0f;
        outNormal[1] = 1.0f;
        outNormal[2] = 0.0f;
        for (const CinemaRock& rock : rocks)
        {
            float q[3];
            float g[3];
            float qLen2 = 0.0f;
            for (int c = 0; c < 3; ++c)
            {
                const float d = p[c] - rock.center[c];
                q[c] = d / rock.radii[c];
                g[c] = d / (rock.radii[c] * rock.radii[c]);
                qLen2 += q[c] * q[c];
            }
            const float minRadius = (std::min)({ rock.radii[0], rock.radii[1], rock.radii[2] });
            const float distance = (std::sqrt(qLen2) - 1.0f) * minRadius;
            if (distance < best)
            {
                best = distance;
                const float gLen = std::sqrt(g[0] * g[0] + g[1] * g[1] + g[2] * g[2]);
                if (gLen > 1e-6f)
                {
                    for (int c = 0; c < 3; ++c)
                    {
                        outNormal[c] = g[c] / gLen;
                    }
                }
            }
        }
        return best;
    }

    Mesh BuildCinemaRockMesh(const std::vector<CinemaRock>& rocks)
    {
        Mesh mesh;
        for (const CinemaRock& rock : rocks)
        {
            const uint32_t base = static_cast<uint32_t>(mesh.vertices.size());
            for (uint32_t ring = 0; ring <= kRings; ++ring)
            {
                const float theta = kPi * float(ring) / float(kRings);
                for (uint32_t seg = 0; seg <= kSegments; ++seg)
                {
                    const float phi = 2.0f * kPi * float(seg) / float(kSegments);
                    // Unit sphere direction, lightly lumped so the rock is not a perfect ellipsoid.
                    const float lump = 1.0f + 0.08f * std::sin(3.0f * phi + rock.center[0]) * std::sin(2.0f * theta + rock.center[2]);
                    const float u[3] = { std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi) };
                    Vertex v{};
                    float n[3];
                    float nLen = 0.0f;
                    for (int c = 0; c < 3; ++c)
                    {
                        v.position[c] = rock.center[c] + u[c] * rock.radii[c] * lump;
                        n[c] = u[c] / rock.radii[c];
                        nLen += n[c] * n[c];
                    }
                    nLen = std::sqrt(nLen);
                    for (int c = 0; c < 3; ++c)
                    {
                        v.normal[c] = n[c] / nLen;
                    }
                    // Wet and darker under the water line.
                    const float wet = v.position[1] < 0.15f ? 0.6f : 1.0f;
                    v.color[0] = 0.32f * wet;
                    v.color[1] = 0.30f * wet;
                    v.color[2] = 0.28f * wet;
                    v.color[3] = 1.0f;
                    v.uv[0] = float(seg) / float(kSegments);
                    v.uv[1] = float(ring) / float(kRings);
                    mesh.vertices.push_back(v);
                }
            }
            const uint32_t stride = kSegments + 1;
            for (uint32_t ring = 0; ring < kRings; ++ring)
            {
                for (uint32_t seg = 0; seg < kSegments; ++seg)
                {
                    const uint32_t a = base + ring * stride + seg;
                    const uint32_t b = a + stride;
                    // Same winding as the beach grid (counter-clockwise seen from outside).
                    mesh.indices.insert(mesh.indices.end(), { a, a + 1, b, a + 1, b + 1, b });
                }
            }
        }
        return mesh;
    }
}
