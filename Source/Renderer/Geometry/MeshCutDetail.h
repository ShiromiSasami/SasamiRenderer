#pragma once

// Helpers shared by the mesh cutters (MeshPlaneSlicer, MeshStrokeCutter). Not a public API.

#include "Common/Math/MathUtil.h"
#include "Renderer/Geometry/MeshPlaneSlicer.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace SasamiEngine::Renderer::Geometry::Detail
{
    using Math::Dot3;

    inline constexpr uint32_t NONE = 0xFFFFFFFFu;

    // Exact position key (-0 folded into +0), so seam duplicates with bit-equal positions match.
    struct PosKey
    {
        uint32_t x = 0;
        uint32_t y = 0;
        uint32_t z = 0;
        bool operator==(const PosKey& other) const { return x == other.x && y == other.y && z == other.z; }
    };

    struct PosKeyHash
    {
        size_t operator()(const PosKey& key) const
        {
            uint64_t h = 1469598103934665603ull;
            for (uint32_t part : { key.x, key.y, key.z })
            {
                h ^= part;
                h *= 1099511628211ull;
            }
            return static_cast<size_t>(h);
        }
    };

    struct EdgeKey
    {
        PosKey from;
        PosKey to;
        bool operator==(const EdgeKey& other) const { return from == other.from && to == other.to; }
    };

    struct EdgeKeyHash
    {
        size_t operator()(const EdgeKey& key) const
        {
            PosKeyHash hash;
            return hash(key.from) * 31u ^ hash(key.to);
        }
    };

    inline uint32_t FloatBits(float value)
    {
        if (value == 0.0f)
        {
            value = 0.0f;
        }
        uint32_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        return bits;
    }

    inline PosKey KeyOf(const float p[3])
    {
        return PosKey{ FloatBits(p[0]), FloatBits(p[1]), FloatBits(p[2]) };
    }

    inline uint32_t TriangleIndexCount(const Mesh& mesh)
    {
        const size_t count = mesh.indices.empty() ? mesh.vertices.size() : mesh.indices.size();
        return static_cast<uint32_t>(count - count % 3);
    }

    inline uint32_t IndexAt(const Mesh& mesh, uint32_t i)
    {
        return mesh.indices.empty() ? i : mesh.indices[i];
    }

    // Loader output is not trusted to index inside the vertex array.
    inline bool TriangleInRange(const Mesh& mesh, uint32_t t)
    {
        const size_t count = mesh.vertices.size();
        return IndexAt(mesh, t) < count && IndexAt(mesh, t + 1) < count && IndexAt(mesh, t + 2) < count;
    }

    inline bool PositionLess(const Vertex& a, const Vertex& b)
    {
        for (int axis = 0; axis < 3; ++axis)
        {
            if (a.position[axis] != b.position[axis])
            {
                return a.position[axis] < b.position[axis];
            }
        }
        return false;
    }

    inline Vertex LerpVertex(const Vertex& a, const Vertex& b, float t)
    {
        Vertex v{};
        for (int k = 0; k < 3; ++k)
        {
            v.position[k] = a.position[k] + (b.position[k] - a.position[k]) * t;
            v.normal[k] = a.normal[k] + (b.normal[k] - a.normal[k]) * t;
        }
        for (int k = 0; k < 4; ++k)
        {
            v.color[k] = a.color[k] + (b.color[k] - a.color[k]) * t;
        }
        for (int k = 0; k < 2; ++k)
        {
            v.uv[k] = a.uv[k] + (b.uv[k] - a.uv[k]) * t;
        }
        const float length = std::sqrt(Dot3(v.normal, v.normal));
        if (length > 0.0f)
        {
            for (int k = 0; k < 3; ++k)
            {
                v.normal[k] /= length;
            }
        }
        return v;
    }

    // One side's output: vertices pulled lazily from the source and from the shared cut vertices.
    struct SideBuilder
    {
        Mesh mesh = MakeEmptyMesh();
        std::vector<uint32_t> fromSource;
        std::vector<uint32_t> fromCut;
        std::vector<uint8_t> onPlane;  // per output vertex

        uint32_t Source(const Mesh& source, uint32_t index, bool vertexOnPlane)
        {
            uint32_t& slot = fromSource[index];
            if (slot == NONE)
            {
                slot = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.push_back(source.vertices[index]);
                onPlane.push_back(vertexOnPlane ? 1 : 0);
            }
            return slot;
        }

        uint32_t Cut(const std::vector<Vertex>& cutVertices, uint32_t index)
        {
            if (index >= fromCut.size())
            {
                fromCut.resize(cutVertices.size(), NONE);
            }
            uint32_t& slot = fromCut[index];
            if (slot == NONE)
            {
                slot = static_cast<uint32_t>(mesh.vertices.size());
                mesh.vertices.push_back(cutVertices[index]);
                onPlane.push_back(1);
            }
            return slot;
        }
    };

    struct Point2
    {
        double x = 0.0;
        double y = 0.0;
    };

    inline double Cross2(const Point2& a, const Point2& b, const Point2& c)
    {
        return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    }

    inline double SignedArea(const std::vector<uint32_t>& loop, const std::vector<Point2>& points)
    {
        double area = 0.0;
        for (size_t i = 0; i < loop.size(); ++i)
        {
            const Point2& a = points[loop[i]];
            const Point2& b = points[loop[(i + 1) % loop.size()]];
            area += a.x * b.y - b.x * a.y;
        }
        return 0.5 * area;
    }

    inline bool PointInPolygon(const Point2& p, const std::vector<uint32_t>& loop, const std::vector<Point2>& points)
    {
        bool inside = false;
        for (size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++)
        {
            const Point2& a = points[loop[i]];
            const Point2& b = points[loop[j]];
            if ((a.y > p.y) != (b.y > p.y))
            {
                const double x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
                if (p.x < x)
                {
                    inside = !inside;
                }
            }
        }
        return inside;
    }

    inline bool SamePoint(const Point2& a, const Point2& b)
    {
        return a.x == b.x && a.y == b.y;
    }

    // Inclusive of the edges.
    inline bool PointInTriangle(const Point2& p, const Point2& a, const Point2& b, const Point2& c)
    {
        return Cross2(a, b, p) >= 0.0 && Cross2(b, c, p) >= 0.0 && Cross2(c, a, p) >= 0.0;
    }

    // Eberly 2008, sec. 3: joins a clockwise hole into a counter-clockwise outer polygon through a
    // mutually visible vertex pair (the hole's rightmost vertex M and an outer vertex P).
    inline void BridgeHole(std::vector<uint32_t>& outer, const std::vector<uint32_t>& hole, const std::vector<Point2>& points)
    {
        size_t mIndex = 0;
        for (size_t i = 1; i < hole.size(); ++i)
        {
            if (points[hole[i]].x > points[hole[mIndex]].x)
            {
                mIndex = i;
            }
        }
        const Point2 m = points[hole[mIndex]];

        // Nearest crossing of the ray M + t (1, 0) with an outer edge.
        double bestX = 0.0;
        size_t bestEdge = NONE;
        for (size_t i = 0; i < outer.size(); ++i)
        {
            const Point2& a = points[outer[i]];
            const Point2& b = points[outer[(i + 1) % outer.size()]];
            // M lies inside, so the nearest crossing is an edge the ray leaves through.
            if ((std::min)(a.y, b.y) > m.y || (std::max)(a.y, b.y) < m.y || a.y == b.y)
            {
                continue;
            }
            const double x = a.x + (m.y - a.y) * (b.x - a.x) / (b.y - a.y);
            if (x < m.x)
            {
                continue;
            }
            if (bestEdge == NONE || x < bestX)
            {
                bestX = x;
                bestEdge = i;
            }
        }

        size_t pIndex = 0;
        if (bestEdge == NONE)
        {
            // Numerical miss: fall back to the nearest outer vertex.
            double bestDistance = -1.0;
            for (size_t i = 0; i < outer.size(); ++i)
            {
                const double dx = points[outer[i]].x - m.x;
                const double dy = points[outer[i]].y - m.y;
                const double distance = dx * dx + dy * dy;
                if (bestDistance < 0.0 || distance < bestDistance)
                {
                    bestDistance = distance;
                    pIndex = i;
                }
            }
        }
        else
        {
            const size_t ia = bestEdge;
            const size_t ib = (bestEdge + 1) % outer.size();
            const Point2 hit{ bestX, m.y };
            if (SamePoint(points[outer[ia]], hit))
            {
                pIndex = ia;
            }
            else if (SamePoint(points[outer[ib]], hit))
            {
                pIndex = ib;
            }
            else
            {
                pIndex = points[outer[ia]].x > points[outer[ib]].x ? ia : ib;
                const Point2 p = points[outer[pIndex]];
                // Reflex outer vertices inside triangle (M, hit, P) can block the view of P;
                // take the one closest in angle to the ray instead.
                Point2 t0 = m, t1 = hit, t2 = p;
                if (Cross2(t0, t1, t2) < 0.0)
                {
                    std::swap(t1, t2);
                }
                double bestCos = -2.0;
                double bestDist = 0.0;
                for (size_t i = 0; i < outer.size(); ++i)
                {
                    if (i == pIndex)
                    {
                        continue;
                    }
                    const Point2& prev = points[outer[(i + outer.size() - 1) % outer.size()]];
                    const Point2& cur = points[outer[i]];
                    const Point2& next = points[outer[(i + 1) % outer.size()]];
                    if (Cross2(prev, cur, next) >= 0.0 || !PointInTriangle(cur, t0, t1, t2))
                    {
                        continue;
                    }
                    const double dx = cur.x - m.x;
                    const double dy = cur.y - m.y;
                    const double length = std::sqrt(dx * dx + dy * dy);
                    if (length <= 0.0)
                    {
                        continue;
                    }
                    const double cosine = dx / length;
                    if (cosine > bestCos || (cosine == bestCos && length < bestDist))
                    {
                        bestCos = cosine;
                        bestDist = length;
                        pIndex = i;
                    }
                }
            }
        }

        std::vector<uint32_t> merged;
        merged.reserve(outer.size() + hole.size() + 2);
        merged.insert(merged.end(), outer.begin(), outer.begin() + pIndex + 1);
        for (size_t k = 0; k <= hole.size(); ++k)
        {
            merged.push_back(hole[(mIndex + k) % hole.size()]);
        }
        merged.insert(merged.end(), outer.begin() + pIndex, outer.end());
        outer = std::move(merged);
    }

    // Counter-clockwise polygon (indices into points) -> triangles in the same orientation.
    inline void EarClip(std::vector<uint32_t> polygon, const std::vector<Point2>& points, double areaEpsilon,
                 std::vector<uint32_t>& outTriangles, uint32_t& forcedEars)
    {
        while (polygon.size() > 3)
        {
            const size_t n = polygon.size();
            bool clipped = false;
            for (size_t i = 0; i < n; ++i)
            {
                const uint32_t ip = polygon[(i + n - 1) % n];
                const uint32_t ic = polygon[i];
                const uint32_t in = polygon[(i + 1) % n];
                const Point2& a = points[ip];
                const Point2& b = points[ic];
                const Point2& c = points[in];
                const double cross = Cross2(a, b, c);
                if (std::abs(cross) <= areaEpsilon)
                {
                    // Collinear or a zero-width spike: clip it as a zero-area triangle. Dropping the
                    // vertex instead would leave a T-junction against the surface edge it splits.
                    outTriangles.insert(outTriangles.end(), { ip, ic, in });
                    polygon.erase(polygon.begin() + static_cast<ptrdiff_t>(i));
                    clipped = true;
                    break;
                }
                if (cross < 0.0)
                {
                    continue;
                }
                bool blocked = false;
                for (size_t j = 0; j < n && !blocked; ++j)
                {
                    const uint32_t iq = polygon[j];
                    if (iq == ip || iq == ic || iq == in)
                    {
                        continue;
                    }
                    const Point2& q = points[iq];
                    if (SamePoint(q, a) || SamePoint(q, b) || SamePoint(q, c))
                    {
                        continue;  // the duplicated bridge vertices
                    }
                    blocked = PointInTriangle(q, a, b, c);
                }
                if (blocked)
                {
                    continue;
                }
                outTriangles.insert(outTriangles.end(), { ip, ic, in });
                polygon.erase(polygon.begin() + static_cast<ptrdiff_t>(i));
                clipped = true;
                break;
            }
            if (!clipped)
            {
                ++forcedEars;
                outTriangles.insert(outTriangles.end(), { polygon[0], polygon[1], polygon[2] });
                polygon.erase(polygon.begin() + 1);
            }
        }
        if (polygon.size() == 3)
        {
            outTriangles.insert(outTriangles.end(), { polygon[0], polygon[1], polygon[2] });
        }
    }
}
