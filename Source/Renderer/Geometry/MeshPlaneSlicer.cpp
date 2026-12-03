#include "Renderer/Geometry/MeshPlaneSlicer.h"
#include "Renderer/Geometry/MeshCutDetail.h"

#include "Common/Math/MathUtil.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace SasamiEngine::Renderer::Geometry
{
    namespace
    {
        using Math::Dot3;

        using namespace Detail;

        // The directed on-plane edges of the parts' triangles, in triangle order.
        std::vector<CapBoundaryEdge> CollectOnPlaneEdges(const std::vector<SliceCapPart>& parts)
        {
            std::vector<CapBoundaryEdge> edges;
            for (const SliceCapPart& part : parts)
            {
                if (part.mesh == nullptr || part.onPlane == nullptr || part.onPlane->size() != part.mesh->vertices.size())
                {
                    continue;
                }
                const std::vector<Vertex>& vertices = part.mesh->vertices;
                const std::vector<uint32_t>& indices = part.mesh->indices;
                const std::vector<uint8_t>& onPlane = *part.onPlane;
                for (size_t t = 0; t + 2 < indices.size(); t += 3)
                {
                    for (int e = 0; e < 3; ++e)
                    {
                        const uint32_t u = indices[t + e];
                        const uint32_t v = indices[t + (e + 1) % 3];
                        if (!onPlane[u] || !onPlane[v])
                        {
                            continue;
                        }
                        CapBoundaryEdge edge;
                        std::copy(vertices[u].position, vertices[u].position + 3, edge.from);
                        std::copy(vertices[v].position, vertices[v].position + 3, edge.to);
                        edges.push_back(edge);
                    }
                }
            }
            return edges;
        }

        // Plane frame: tangent x bitangent = normal (unit).
        void PlaneFrame(const float normal[3], float tangent[3], float bitangent[3])
        {
            const int minAxis = std::abs(normal[0]) <= std::abs(normal[1])
                ? (std::abs(normal[0]) <= std::abs(normal[2]) ? 0 : 2)
                : (std::abs(normal[1]) <= std::abs(normal[2]) ? 1 : 2);
            float axis[3] = { 0, 0, 0 };
            axis[minAxis] = 1.0f;
            tangent[0] = normal[1] * axis[2] - normal[2] * axis[1];
            tangent[1] = normal[2] * axis[0] - normal[0] * axis[2];
            tangent[2] = normal[0] * axis[1] - normal[1] * axis[0];
            const float tangentLength = std::sqrt(Dot3(tangent, tangent));
            for (int k = 0; k < 3; ++k)
            {
                tangent[k] /= tangentLength;
            }
            bitangent[0] = normal[1] * tangent[2] - normal[2] * tangent[1];
            bitangent[1] = normal[2] * tangent[0] - normal[0] * tangent[2];
            bitangent[2] = normal[0] * tangent[1] - normal[1] * tangent[0];
        }

        // Caps one side from directed boundary edges in the plane (surface winding; reverse pairs cancel).
        void BuildCap(const std::vector<CapBoundaryEdge>& boundary, const float normal[3], const float tangent[3],
                      const float bitangent[3], float capNormalSign, float capUvScale, double areaEpsilon, Mesh& outCap,
                      MeshSliceStats& stats)
        {
            std::unordered_map<EdgeKey, int, EdgeKeyHash> edgeCount;
            std::unordered_map<PosKey, std::array<float, 3>, PosKeyHash> positions;
            for (const CapBoundaryEdge& edge : boundary)
            {
                const PosKey ku = KeyOf(edge.from);
                const PosKey kv = KeyOf(edge.to);
                if (ku == kv)
                {
                    continue;
                }
                positions.emplace(ku, std::array<float, 3>{ edge.from[0], edge.from[1], edge.from[2] });
                positions.emplace(kv, std::array<float, 3>{ edge.to[0], edge.to[1], edge.to[2] });
                auto reverse = edgeCount.find(EdgeKey{ kv, ku });
                if (reverse != edgeCount.end() && reverse->second > 0)
                {
                    --reverse->second;
                }
                else
                {
                    ++edgeCount[EdgeKey{ ku, kv }];
                }
            }

            // Chain the uncancelled edges into loops.
            struct Edge
            {
                PosKey from;
                PosKey to;
            };
            std::vector<Edge> edges;
            for (const auto& [key, count] : edgeCount)
            {
                for (int k = 0; k < count; ++k)
                {
                    edges.push_back(Edge{ key.from, key.to });
                }
            }
            // Deterministic order (unordered_map iteration is not).
            std::sort(edges.begin(), edges.end(), [](const Edge& a, const Edge& b) {
                const uint32_t ka[6] = { a.from.x, a.from.y, a.from.z, a.to.x, a.to.y, a.to.z };
                const uint32_t kb[6] = { b.from.x, b.from.y, b.from.z, b.to.x, b.to.y, b.to.z };
                return std::lexicographical_compare(ka, ka + 6, kb, kb + 6);
            });
            std::unordered_map<PosKey, std::vector<uint32_t>, PosKeyHash> outgoing;
            for (uint32_t i = 0; i < edges.size(); ++i)
            {
                outgoing[edges[i].from].push_back(i);
            }

            std::vector<Point2> points;
            std::vector<const float*> pointPositions;
            std::unordered_map<PosKey, uint32_t, PosKeyHash> pointIndex;
            const auto pointOf = [&](const PosKey& key) {
                auto found = pointIndex.find(key);
                if (found != pointIndex.end())
                {
                    return found->second;
                }
                const float* p = positions[key].data();
                const uint32_t index = static_cast<uint32_t>(points.size());
                points.push_back(Point2{ static_cast<double>(Dot3(p, tangent)), static_cast<double>(Dot3(p, bitangent)) });
                pointPositions.push_back(p);
                pointIndex.emplace(key, index);
                return index;
            };

            std::vector<std::vector<uint32_t>> loops;
            std::vector<uint8_t> used(edges.size(), 0);
            for (uint32_t start = 0; start < edges.size(); ++start)
            {
                if (used[start])
                {
                    continue;
                }
                used[start] = 1;
                std::vector<PosKey> chain{ edges[start].from };
                PosKey current = edges[start].to;
                bool closed = false;
                while (true)
                {
                    if (current == chain.front())
                    {
                        closed = true;
                        break;
                    }
                    chain.push_back(current);
                    uint32_t next = NONE;
                    for (uint32_t candidate : outgoing[current])
                    {
                        if (!used[candidate])
                        {
                            next = candidate;
                            break;
                        }
                    }
                    if (next == NONE)
                    {
                        break;
                    }
                    used[next] = 1;
                    current = edges[next].to;
                }
                if (!closed || chain.size() < 3)
                {
                    ++stats.openChains;
                    continue;
                }
                // The cap runs against the boundary, so its triangles continue the surface winding.
                std::vector<uint32_t> loop;
                loop.reserve(chain.size());
                for (auto it = chain.rbegin(); it != chain.rend(); ++it)
                {
                    loop.push_back(pointOf(*it));
                }
                loops.push_back(std::move(loop));
            }
            if (loops.empty())
            {
                return;
            }

            std::vector<double> areas(loops.size());
            size_t largest = 0;
            for (size_t i = 0; i < loops.size(); ++i)
            {
                areas[i] = SignedArea(loops[i], points);
                if (std::abs(areas[i]) > std::abs(areas[largest]))
                {
                    largest = i;
                }
            }
            // Mirror the plane frame so outer loops are counter-clockwise for the 2D steps; the
            // triangles keep the loops' index order, so their 3D winding is unaffected.
            if (areas[largest] < 0.0)
            {
                for (Point2& p : points)
                {
                    p.y = -p.y;
                }
                for (double& area : areas)
                {
                    area = -area;
                }
            }

            std::vector<size_t> outers;
            std::vector<size_t> holes;
            for (size_t i = 0; i < loops.size(); ++i)
            {
                if (std::abs(areas[i]) <= areaEpsilon)
                {
                    continue;
                }
                (areas[i] > 0.0 ? outers : holes).push_back(i);
            }
            std::vector<std::vector<size_t>> holesOf(loops.size());
            for (size_t hole : holes)
            {
                size_t owner = NONE;
                for (size_t outer : outers)
                {
                    if (PointInPolygon(points[loops[hole][0]], loops[outer], points)
                        && (owner == NONE || areas[outer] < areas[owner]))
                    {
                        owner = outer;
                    }
                }
                if (owner == NONE)
                {
                    ++stats.orphanHoles;
                    continue;
                }
                holesOf[owner].push_back(hole);
            }

            std::vector<uint32_t> triangles;
            for (size_t outer : outers)
            {
                std::vector<uint32_t> polygon = loops[outer];
                std::vector<size_t>& own = holesOf[outer];
                const auto maxX = [&](size_t loop) {
                    double best = -1e300;
                    for (uint32_t index : loops[loop])
                    {
                        best = (std::max)(best, points[index].x);
                    }
                    return best;
                };
                std::sort(own.begin(), own.end(), [&](size_t a, size_t b) { return maxX(a) > maxX(b); });
                for (size_t hole : own)
                {
                    BridgeHole(polygon, loops[hole], points);
                    ++stats.capHoles;
                }
                EarClip(std::move(polygon), points, areaEpsilon, triangles, stats.forcedEars);
                ++stats.capLoops;
            }
            if (triangles.empty())
            {
                return;
            }

            const uint32_t base = static_cast<uint32_t>(outCap.vertices.size());
            for (size_t i = 0; i < points.size(); ++i)
            {
                Vertex v{};
                const float* p = pointPositions[i];
                for (int k = 0; k < 3; ++k)
                {
                    v.position[k] = p[k];
                    v.normal[k] = normal[k] * capNormalSign;
                }
                for (int k = 0; k < 4; ++k)
                {
                    v.color[k] = 1.0f;
                }
                v.uv[0] = Dot3(p, tangent) * capUvScale;
                v.uv[1] = Dot3(p, bitangent) * capUvScale;
                outCap.vertices.push_back(v);
            }
            for (uint32_t index : triangles)
            {
                outCap.indices.push_back(base + index);
            }
            stats.capTriangles += static_cast<uint32_t>(triangles.size() / 3);
        }
    }

    Mesh MakeEmptyMesh()
    {
        Mesh mesh;
        mesh.vertices.clear();
        mesh.indices.clear();
        return mesh;
    }

    void AppendMesh(Mesh& dst, const Mesh& src)
    {
        const uint32_t base = static_cast<uint32_t>(dst.vertices.size());
        dst.vertices.insert(dst.vertices.end(), src.vertices.begin(), src.vertices.end());
        const uint32_t count = TriangleIndexCount(src);
        for (uint32_t i = 0; i < count; ++i)
        {
            dst.indices.push_back(base + IndexAt(src, i));
        }
    }

    bool SliceMesh(const Mesh& mesh, const SlicePlane& plane, const MeshSliceSettings& settings, MeshSliceResult& out)
    {
        out = MeshSliceResult{};
        out.positive = MakeEmptyMesh();
        out.negative = MakeEmptyMesh();
        out.positiveCap = MakeEmptyMesh();
        out.negativeCap = MakeEmptyMesh();

        const uint32_t indexCount = TriangleIndexCount(mesh);
        if (indexCount == 0)
        {
            return false;
        }

        float normal[3] = { plane.normal[0], plane.normal[1], plane.normal[2] };
        const float length = std::sqrt(Dot3(normal, normal));
        if (!(length > 0.0f))
        {
            return false;
        }
        for (float& c : normal)
        {
            c /= length;
        }
        const float distance = plane.distance / length;

        float boundsMin[3] = { 0, 0, 0 };
        float boundsMax[3] = { 0, 0, 0 };
        for (size_t i = 0; i < mesh.vertices.size(); ++i)
        {
            for (int k = 0; k < 3; ++k)
            {
                const float p = mesh.vertices[i].position[k];
                boundsMin[k] = i == 0 ? p : (std::min)(boundsMin[k], p);
                boundsMax[k] = i == 0 ? p : (std::max)(boundsMax[k], p);
            }
        }
        const float extent[3] = { boundsMax[0] - boundsMin[0], boundsMax[1] - boundsMin[1], boundsMax[2] - boundsMin[2] };
        const float diagonal = (std::max)(std::sqrt(Dot3(extent, extent)), 1e-30f);
        const float epsilon = settings.planeEpsilon > 0.0f ? settings.planeEpsilon : diagonal * 1e-6f;

        const size_t vertexCount = mesh.vertices.size();
        std::vector<float> signedDistance(vertexCount);
        std::vector<int8_t> side(vertexCount);
        for (size_t i = 0; i < vertexCount; ++i)
        {
            const float s = Dot3(normal, mesh.vertices[i].position) - distance;
            signedDistance[i] = s;
            side[i] = s > epsilon ? 1 : (s < -epsilon ? -1 : 0);
        }

        SideBuilder positive;
        SideBuilder negative;
        positive.fromSource.assign(vertexCount, NONE);
        negative.fromSource.assign(vertexCount, NONE);

        std::vector<Vertex> cutVertices;
        std::unordered_map<uint64_t, uint32_t> cutOfEdge;
        const auto cutVertex = [&](uint32_t a, uint32_t b) {
            const uint64_t key = (static_cast<uint64_t>((std::min)(a, b)) << 32) | (std::max)(a, b);
            auto found = cutOfEdge.find(key);
            if (found != cutOfEdge.end())
            {
                return found->second;
            }
            // Ordered by position, so seam duplicates (other indices, same positions) give the same point.
            uint32_t p = a;
            uint32_t q = b;
            if (PositionLess(mesh.vertices[q], mesh.vertices[p]))
            {
                std::swap(p, q);
            }
            const float sp = signedDistance[p];
            const float sq = signedDistance[q];
            const float t = sp / (sp - sq);
            const uint32_t index = static_cast<uint32_t>(cutVertices.size());
            cutVertices.push_back(LerpVertex(mesh.vertices[p], mesh.vertices[q], t));
            cutOfEdge.emplace(key, index);
            return index;
        };

        struct Ref
        {
            bool cut;
            uint32_t index;
        };

        for (uint32_t t = 0; t < indexCount; t += 3)
        {
            const uint32_t tri[3] = { IndexAt(mesh, t), IndexAt(mesh, t + 1), IndexAt(mesh, t + 2) };
            if (tri[0] >= vertexCount || tri[1] >= vertexCount || tri[2] >= vertexCount)
            {
                continue;
            }
            const int8_t s[3] = { side[tri[0]], side[tri[1]], side[tri[2]] };
            const bool anyPositive = s[0] > 0 || s[1] > 0 || s[2] > 0;
            const bool anyNegative = s[0] < 0 || s[1] < 0 || s[2] < 0;

            const auto emitWhole = [&](SideBuilder& builder) {
                for (uint32_t index : tri)
                {
                    builder.mesh.indices.push_back(builder.Source(mesh, index, side[index] == 0));
                }
            };

            if (!anyPositive && !anyNegative)
            {
                // In the plane: it bounds the side its normal points away from.
                float n[3] = { 0, 0, 0 };
                for (uint32_t index : tri)
                {
                    for (int k = 0; k < 3; ++k)
                    {
                        n[k] += mesh.vertices[index].normal[k];
                    }
                }
                emitWhole(Dot3(n, normal) > 0.0f ? negative : positive);
                continue;
            }
            if (!anyNegative)
            {
                emitWhole(positive);
                continue;
            }
            if (!anyPositive)
            {
                emitWhole(negative);
                continue;
            }

            ++out.stats.cutTriangles;
            for (int sign : { 1, -1 })
            {
                SideBuilder& builder = sign > 0 ? positive : negative;
                Ref polygon[4];
                int count = 0;
                for (int e = 0; e < 3; ++e)
                {
                    const uint32_t a = tri[e];
                    const uint32_t b = tri[(e + 1) % 3];
                    const int sa = side[a] * sign;
                    const int sb = side[b] * sign;
                    if (sa >= 0)
                    {
                        polygon[count++] = Ref{ false, a };
                    }
                    if (sa * sb < 0)
                    {
                        polygon[count++] = Ref{ true, cutVertex(a, b) };
                    }
                }
                if (count < 3)
                {
                    continue;
                }
                uint32_t local[4];
                for (int k = 0; k < count; ++k)
                {
                    local[k] = polygon[k].cut ? builder.Cut(cutVertices, polygon[k].index)
                                              : builder.Source(mesh, polygon[k].index, side[polygon[k].index] == 0);
                }
                for (int k = 1; k + 1 < count; ++k)
                {
                    builder.mesh.indices.insert(builder.mesh.indices.end(), { local[0], local[k], local[k + 1] });
                }
            }
        }

        out.positive = std::move(positive.mesh);
        out.negative = std::move(negative.mesh);
        out.positiveOnPlane = std::move(positive.onPlane);
        out.negativeOnPlane = std::move(negative.onPlane);
        if (settings.caps)
        {
            MeshSliceSettings capSettings = settings;
            capSettings.planeEpsilon = epsilon;
            BuildSliceCap({ SliceCapPart{ &out.positive, &out.positiveOnPlane } }, plane, true, capSettings,
                          out.positiveCap, out.stats);
            BuildSliceCap({ SliceCapPart{ &out.negative, &out.negativeOnPlane } }, plane, false, capSettings,
                          out.negativeCap, out.stats);
        }
        return true;
    }

    void BuildSliceCap(const std::vector<SliceCapPart>& parts, const SlicePlane& plane, bool positiveSide,
                       const MeshSliceSettings& settings, Mesh& outCap, MeshSliceStats& stats)
    {
        float normal[3] = { plane.normal[0], plane.normal[1], plane.normal[2] };
        const float length = std::sqrt(Dot3(normal, normal));
        if (!(length > 0.0f))
        {
            return;
        }
        for (float& c : normal)
        {
            c /= length;
        }
        // Same tolerance scale as the cut: planeEpsilon is 1e-6 of the diagonal.
        float epsilon = settings.planeEpsilon;
        if (!(epsilon > 0.0f))
        {
            float boundsMin[3] = { 0, 0, 0 };
            float boundsMax[3] = { 0, 0, 0 };
            bool any = false;
            for (const SliceCapPart& part : parts)
            {
                if (part.mesh == nullptr)
                {
                    continue;
                }
                for (const Vertex& vertex : part.mesh->vertices)
                {
                    for (int k = 0; k < 3; ++k)
                    {
                        boundsMin[k] = any ? (std::min)(boundsMin[k], vertex.position[k]) : vertex.position[k];
                        boundsMax[k] = any ? (std::max)(boundsMax[k], vertex.position[k]) : vertex.position[k];
                    }
                    any = true;
                }
            }
            const float extent[3] = { boundsMax[0] - boundsMin[0], boundsMax[1] - boundsMin[1], boundsMax[2] - boundsMin[2] };
            epsilon = (std::max)(std::sqrt(Dot3(extent, extent)), 1e-30f) * 1e-6f;
        }
        const double areaEpsilon = static_cast<double>(epsilon) * epsilon;

        float tangent[3];
        float bitangent[3];
        PlaneFrame(normal, tangent, bitangent);
        BuildCap(CollectOnPlaneEdges(parts), normal, tangent, bitangent, positiveSide ? -1.0f : 1.0f, settings.capUvScale,
                 areaEpsilon, outCap, stats);
    }

    void BuildPlanarCap(const std::vector<CapBoundaryEdge>& edges, const float planeNormal[3], float capNormalSign,
                        float capUvScale, float epsilon, Mesh& outCap, MeshSliceStats& stats)
    {
        float normal[3] = { planeNormal[0], planeNormal[1], planeNormal[2] };
        const float length = std::sqrt(Dot3(normal, normal));
        if (!(length > 0.0f) || !(epsilon > 0.0f))
        {
            return;
        }
        for (float& c : normal)
        {
            c /= length;
        }
        float tangent[3];
        float bitangent[3];
        PlaneFrame(normal, tangent, bitangent);
        BuildCap(edges, normal, tangent, bitangent, capNormalSign, capUvScale, static_cast<double>(epsilon) * epsilon, outCap,
                 stats);
    }

    double SignedMeshVolume(const Mesh& mesh)
    {
        double volume = 0.0;
        const uint32_t count = TriangleIndexCount(mesh);
        for (uint32_t t = 0; t < count; t += 3)
        {
            if (!TriangleInRange(mesh, t))
            {
                continue;
            }
            const float* a = mesh.vertices[IndexAt(mesh, t)].position;
            const float* b = mesh.vertices[IndexAt(mesh, t + 1)].position;
            const float* c = mesh.vertices[IndexAt(mesh, t + 2)].position;
            const double cx = static_cast<double>(b[1]) * c[2] - static_cast<double>(b[2]) * c[1];
            const double cy = static_cast<double>(b[2]) * c[0] - static_cast<double>(b[0]) * c[2];
            const double cz = static_cast<double>(b[0]) * c[1] - static_cast<double>(b[1]) * c[0];
            volume += (a[0] * cx + a[1] * cy + a[2] * cz) / 6.0;
        }
        return volume;
    }

    uint32_t CountOpenEdges(const Mesh& mesh)
    {
        std::unordered_map<EdgeKey, int, EdgeKeyHash> balance;
        const uint32_t count = TriangleIndexCount(mesh);
        for (uint32_t t = 0; t < count; t += 3)
        {
            if (!TriangleInRange(mesh, t))
            {
                continue;
            }
            for (int e = 0; e < 3; ++e)
            {
                const PosKey u = KeyOf(mesh.vertices[IndexAt(mesh, t + e)].position);
                const PosKey v = KeyOf(mesh.vertices[IndexAt(mesh, t + (e + 1) % 3)].position);
                if (u == v)
                {
                    continue;
                }
                auto reverse = balance.find(EdgeKey{ v, u });
                if (reverse != balance.end() && reverse->second > 0)
                {
                    --reverse->second;
                }
                else
                {
                    ++balance[EdgeKey{ u, v }];
                }
            }
        }
        uint32_t open = 0;
        for (const auto& entry : balance)
        {
            open += static_cast<uint32_t>(entry.second);
        }
        return open;
    }
}
