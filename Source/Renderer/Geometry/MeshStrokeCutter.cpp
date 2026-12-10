#include "Renderer/Geometry/MeshStrokeCutter.h"
#include "Renderer/Geometry/MeshCutDetail.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <unordered_map>
#include <vector>

namespace SasamiEngine::inline Renderer::Geometry
{
    namespace
    {
        using namespace Detail;

        struct D3
        {
            double x = 0.0;
            double y = 0.0;
            double z = 0.0;
        };

        D3 ToD3(const float p[3]) { return D3{ p[0], p[1], p[2] }; }
        D3 operator+(const D3& a, const D3& b) { return D3{ a.x + b.x, a.y + b.y, a.z + b.z }; }
        D3 operator-(const D3& a, const D3& b) { return D3{ a.x - b.x, a.y - b.y, a.z - b.z }; }
        D3 operator*(const D3& a, double s) { return D3{ a.x * s, a.y * s, a.z * s }; }
        double Dot(const D3& a, const D3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
        D3 Cross(const D3& a, const D3& b) { return D3{ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
        double Length(const D3& a) { return std::sqrt(Dot(a, a)); }

        struct P2
        {
            double x = 0.0;
            double y = 0.0;
        };

        double Cross2d(const P2& a, const P2& b) { return a.x * b.y - a.y * b.x; }

        // Crossing of segment pq (u in (0, 1)) with segment s0 s1 (v in [0, 1), so a crossing at a polygon corner
        // counts for one of its two edges only).
        bool SegmentCross(const P2& p, const P2& q, const P2& s0, const P2& s1, double& u, double& v)
        {
            const P2 r{ q.x - p.x, q.y - p.y };
            const P2 s{ s1.x - s0.x, s1.y - s0.y };
            const double d = Cross2d(r, s);
            if (d == 0.0)
            {
                return false;
            }
            const P2 w{ s0.x - p.x, s0.y - p.y };
            u = Cross2d(w, s) / d;
            v = Cross2d(w, r) / d;
            return u > 0.0 && u < 1.0 && v >= 0.0 && v < 1.0;
        }

        // p - eye = (x * right + y * up + forward) * z: the coefficients (x z, y z, z) are (p - eye) * B^-1
        // with B's rows right, up, forward (row vectors).
        struct Frame
        {
            D3 eye;
            D3 right;
            D3 up;
            D3 forward;
            double inverse[9] = {};
            D3 depthAxis;  // z = (p - eye) . depthAxis

            bool Init(const StrokeCutter& cutter)
            {
                eye = ToD3(cutter.eye);
                right = ToD3(cutter.right);
                up = ToD3(cutter.up);
                forward = ToD3(cutter.forward);
                const double m[9] = { right.x, right.y, right.z, up.x, up.y, up.z, forward.x, forward.y, forward.z };
                const double det = m[0] * (m[4] * m[8] - m[5] * m[7]) - m[1] * (m[3] * m[8] - m[5] * m[6])
                                 + m[2] * (m[3] * m[7] - m[4] * m[6]);
                const double scale = Length(right) * Length(up) * Length(forward);
                if (!(std::abs(det) > 1e-12 * scale))
                {
                    return false;
                }
                const double inv = 1.0 / det;
                inverse[0] = (m[4] * m[8] - m[5] * m[7]) * inv;
                inverse[1] = (m[2] * m[7] - m[1] * m[8]) * inv;
                inverse[2] = (m[1] * m[5] - m[2] * m[4]) * inv;
                inverse[3] = (m[5] * m[6] - m[3] * m[8]) * inv;
                inverse[4] = (m[0] * m[8] - m[2] * m[6]) * inv;
                inverse[5] = (m[2] * m[3] - m[0] * m[5]) * inv;
                inverse[6] = (m[3] * m[7] - m[4] * m[6]) * inv;
                inverse[7] = (m[1] * m[6] - m[0] * m[7]) * inv;
                inverse[8] = (m[0] * m[4] - m[1] * m[3]) * inv;
                depthAxis = D3{ inverse[2], inverse[5], inverse[8] };
                return true;
            }

            double Depth(const D3& p) const { return Dot(p - eye, depthAxis); }

            // False when p is not in front (z <= minDepth).
            bool Project(const D3& p, double minDepth, P2& out, double& depth) const
            {
                const D3 q = p - eye;
                const double a = q.x * inverse[0] + q.y * inverse[3] + q.z * inverse[6];
                const double b = q.x * inverse[1] + q.y * inverse[4] + q.z * inverse[7];
                depth = q.x * inverse[2] + q.y * inverse[5] + q.z * inverse[8];
                if (!(depth > minDepth))
                {
                    return false;
                }
                out = P2{ a / depth, b / depth };
                return true;
            }

            D3 Ray(const P2& p) const { return right * p.x + up * p.y + forward; }
        };

        std::vector<P2> CleanPolygon(const std::vector<float>& flat, bool closed)
        {
            std::vector<P2> points;
            for (size_t i = 0; i + 1 < flat.size(); i += 2)
            {
                const P2 p{ flat[i], flat[i + 1] };
                if (!std::isfinite(p.x) || !std::isfinite(p.y))
                {
                    continue;
                }
                if (!points.empty() && points.back().x == p.x && points.back().y == p.y)
                {
                    continue;
                }
                points.push_back(p);
            }
            while (closed && points.size() > 1 && points.front().x == points.back().x && points.front().y == points.back().y)
            {
                points.pop_back();
            }
            return points;
        }

        double PolygonArea(const std::vector<P2>& points)
        {
            double area = 0.0;
            for (size_t i = 0; i < points.size(); ++i)
            {
                area += Cross2d(points[i], points[(i + 1) % points.size()]);
            }
            return 0.5 * area;
        }

        // Uniform grid over the polygon's edges: edge candidates for a box, and an even-odd inside test that
        // only looks at the cells of one row.
        class SegmentGrid
        {
        public:
            void Build(const std::vector<P2>& points)
            {
                m_points = &points;
                m_count = points.size();
                m_min = points.front();
                m_max = points.front();
                for (const P2& p : points)
                {
                    m_min.x = (std::min)(m_min.x, p.x);
                    m_min.y = (std::min)(m_min.y, p.y);
                    m_max.x = (std::max)(m_max.x, p.x);
                    m_max.y = (std::max)(m_max.y, p.y);
                }
                const int cells = static_cast<int>(std::ceil(std::sqrt(static_cast<double>(m_count)) * 2.0));
                m_columns = (std::clamp)(cells, 1, 256);
                m_rows = m_columns;
                m_cellX = (std::max)((m_max.x - m_min.x) / m_columns, 1e-300);
                m_cellY = (std::max)((m_max.y - m_min.y) / m_rows, 1e-300);
                m_cells.assign(static_cast<size_t>(m_columns) * m_rows, {});
                for (uint32_t j = 0; j < m_count; ++j)
                {
                    const P2& a = points[j];
                    const P2& b = points[(j + 1) % m_count];
                    const int c0 = Column((std::min)(a.x, b.x));
                    const int c1 = Column((std::max)(a.x, b.x));
                    const int r0 = Row((std::min)(a.y, b.y));
                    const int r1 = Row((std::max)(a.y, b.y));
                    for (int r = r0; r <= r1; ++r)
                    {
                        for (int c = c0; c <= c1; ++c)
                        {
                            m_cells[static_cast<size_t>(r) * m_columns + c].push_back(j);
                        }
                    }
                }
            }

            // Edges whose box overlaps [lo, hi], ascending.
            void Candidates(const P2& lo, const P2& hi, std::vector<uint32_t>& out) const
            {
                out.clear();
                if (hi.x < m_min.x || lo.x > m_max.x || hi.y < m_min.y || lo.y > m_max.y)
                {
                    return;
                }
                const std::vector<P2>& points = *m_points;
                for (int r = Row(lo.y); r <= Row(hi.y); ++r)
                {
                    for (int c = Column(lo.x); c <= Column(hi.x); ++c)
                    {
                        for (uint32_t j : m_cells[static_cast<size_t>(r) * m_columns + c])
                        {
                            const P2& a = points[j];
                            const P2& b = points[(j + 1) % m_count];
                            if ((std::max)(a.x, b.x) < lo.x || (std::min)(a.x, b.x) > hi.x || (std::max)(a.y, b.y) < lo.y
                                || (std::min)(a.y, b.y) > hi.y)
                            {
                                continue;
                            }
                            out.push_back(j);
                        }
                    }
                }
                std::sort(out.begin(), out.end());
                out.erase(std::unique(out.begin(), out.end()), out.end());
            }

            // Even-odd rule (the crossing test of Detail::PointInPolygon); each crossing is counted in the
            // cell that holds its x, so an edge listed in several cells of the row counts once.
            bool Inside(const P2& p) const
            {
                if (p.y < m_min.y || p.y > m_max.y || p.x > m_max.x)
                {
                    return false;
                }
                const std::vector<P2>& points = *m_points;
                const int row = Row(p.y);
                bool inside = false;
                for (int c = (std::max)(Column(p.x), 0); c < m_columns; ++c)
                {
                    for (uint32_t j : m_cells[static_cast<size_t>(row) * m_columns + c])
                    {
                        const P2& a = points[j];
                        const P2& b = points[(j + 1) % m_count];
                        if ((a.y > p.y) == (b.y > p.y))
                        {
                            continue;
                        }
                        double x = a.x + (p.y - a.y) * (b.x - a.x) / (b.y - a.y);
                        x = (std::clamp)(x, (std::min)(a.x, b.x), (std::max)(a.x, b.x));
                        if (Column(x) != c || !(p.x < x))
                        {
                            continue;
                        }
                        inside = !inside;
                    }
                }
                return inside;
            }

        private:
            int Column(double x) const
            {
                return (std::clamp)(static_cast<int>(std::floor((x - m_min.x) / m_cellX)), 0, m_columns - 1);
            }
            int Row(double y) const
            {
                return (std::clamp)(static_cast<int>(std::floor((y - m_min.y) / m_cellY)), 0, m_rows - 1);
            }

            const std::vector<P2>* m_points = nullptr;
            size_t m_count = 0;
            P2 m_min;
            P2 m_max;
            int m_columns = 1;
            int m_rows = 1;
            double m_cellX = 1.0;
            double m_cellY = 1.0;
            std::vector<std::vector<uint32_t>> m_cells;
        };

        bool SelfIntersects(const std::vector<P2>& points, const SegmentGrid& grid)
        {
            const size_t n = points.size();
            std::vector<uint32_t> candidates;
            for (uint32_t i = 0; i < n; ++i)
            {
                const P2& a = points[i];
                const P2& b = points[(i + 1) % n];
                grid.Candidates(P2{ (std::min)(a.x, b.x), (std::min)(a.y, b.y) }, P2{ (std::max)(a.x, b.x), (std::max)(a.y, b.y) },
                                candidates);
                for (uint32_t j : candidates)
                {
                    if (j <= i || j == (i + 1) % n || (j + 1) % n == i)
                    {
                        continue;
                    }
                    const P2& c = points[j];
                    const P2& d = points[(j + 1) % n];
                    const P2 r{ b.x - a.x, b.y - a.y };
                    const P2 s{ d.x - c.x, d.y - c.y };
                    const double den = Cross2d(r, s);
                    if (den == 0.0)
                    {
                        continue;  // parallel (a collinear overlap is not detected)
                    }
                    const P2 w{ c.x - a.x, c.y - a.y };
                    const double u = Cross2d(w, s) / den;
                    const double v = Cross2d(w, r) / den;
                    if (u >= 0.0 && u <= 1.0 && v >= 0.0 && v <= 1.0)
                    {
                        return true;
                    }
                }
            }
            return false;
        }

        struct EdgeNodeKey
        {
            uint32_t p = 0;
            uint32_t q = 0;
            uint32_t segment = 0;
            bool operator==(const EdgeNodeKey& other) const { return p == other.p && q == other.q && segment == other.segment; }
        };

        struct EdgeNodeKeyHash
        {
            size_t operator()(const EdgeNodeKey& key) const
            {
                uint64_t h = 1469598103934665603ull;
                for (uint32_t part : { key.p, key.q, key.segment })
                {
                    h ^= part;
                    h *= 1099511628211ull;
                }
                return static_cast<size_t>(h);
            }
        };

        // One side's output mesh, sharing source vertices and edge cut points between its triangles.
        struct PartBuilder
        {
            Mesh mesh = MakeEmptyMesh();
            std::vector<uint32_t> fromSource;
            std::unordered_map<EdgeNodeKey, uint32_t, EdgeNodeKeyHash> fromEdge;

            uint32_t Source(const Mesh& source, uint32_t index)
            {
                uint32_t& slot = fromSource[index];
                if (slot == NONE)
                {
                    slot = Add(source.vertices[index]);
                }
                return slot;
            }
            uint32_t Edge(const EdgeNodeKey& key, const Vertex& vertex)
            {
                auto found = fromEdge.find(key);
                if (found != fromEdge.end())
                {
                    return found->second;
                }
                const uint32_t index = Add(vertex);
                fromEdge.emplace(key, index);
                return index;
            }
            uint32_t Add(const Vertex& vertex)
            {
                mesh.vertices.push_back(vertex);
                return static_cast<uint32_t>(mesh.vertices.size() - 1);
            }
        };

        struct RayHit
        {
            double s = 0.0;
            float position[3] = { 0.0f, 0.0f, 0.0f };
        };

        enum class NodeKind : uint8_t
        {
            Corner,
            Edge,
            Pierce,
        };

        struct Node
        {
            NodeKind kind = NodeKind::Corner;
            uint32_t source = 0;      // Corner: source vertex
            EdgeNodeKey edge;         // Edge
            uint32_t corner = 0;      // Pierce: polygon corner (ray) index
            double rayS = 0.0;        // Pierce: ray parameter
            Vertex vertex{};
        };

        struct Chain
        {
            std::vector<uint32_t> nodes;
            std::vector<uint32_t> links;  // links[i] = wedge of nodes[i] -> nodes[i + 1]
        };

        struct Polygon
        {
            std::vector<uint32_t> outer;  // counter-clockwise in the triangle frame
            std::vector<uint32_t> hole;   // clockwise, or empty
        };

        uint64_t LinkKey(uint32_t a, uint32_t b)
        {
            return (static_cast<uint64_t>((std::min)(a, b)) << 32) | (std::max)(a, b);
        }

        class StrokeCutContext
        {
        public:
            StrokeCutContext(const Frame& frame, const std::vector<P2>& stroke, const SegmentGrid& grid,
                             const std::vector<D3>& rays, const std::vector<D3>& wedgeNormals, double behindDepth,
                             double epsilon, const P2& parityFar, StrokeCutStats& stats)
                : m_frame(frame), m_stroke(stroke), m_grid(grid), m_rays(rays), m_wedgeNormals(wedgeNormals),
                  m_behindDepth(behindDepth), m_areaEpsilon(epsilon * epsilon), m_parityFar(parityFar), m_stats(stats),
                  m_rayHits(stroke.size()), m_wedgeEdges(stroke.size())
            {
            }

            void Process(const Mesh& mesh, Mesh& inside, Mesh& outside)
            {
                m_mesh = &mesh;
                const size_t vertexCount = mesh.vertices.size();
                m_projected.assign(vertexCount, P2{});
                m_depth.assign(vertexCount, 0.0);
                for (size_t i = 0; i < vertexCount; ++i)
                {
                    m_frame.Project(ToD3(mesh.vertices[i].position), -1e300, m_projected[i], m_depth[i]);
                }
                PartBuilder in;
                PartBuilder out;
                in.fromSource.assign(vertexCount, NONE);
                out.fromSource.assign(vertexCount, NONE);

                const uint32_t indexCount = TriangleIndexCount(mesh);
                for (uint32_t t = 0; t < indexCount; t += 3)
                {
                    if (!TriangleInRange(mesh, t))
                    {
                        continue;
                    }
                    const uint32_t tri[3] = { IndexAt(mesh, t), IndexAt(mesh, t + 1), IndexAt(mesh, t + 2) };
                    const auto emitWhole = [&](PartBuilder& builder) {
                        for (uint32_t index : tri)
                        {
                            builder.mesh.indices.push_back(builder.Source(mesh, index));
                        }
                    };
                    if (m_depth[tri[0]] <= m_behindDepth || m_depth[tri[1]] <= m_behindDepth || m_depth[tri[2]] <= m_behindDepth)
                    {
                        ++m_stats.behindTriangles;
                        emitWhole(out);
                        continue;
                    }
                    const P2& a = m_projected[tri[0]];
                    const P2& b = m_projected[tri[1]];
                    const P2& c = m_projected[tri[2]];
                    const P2 lo{ (std::min)({ a.x, b.x, c.x }), (std::min)({ a.y, b.y, c.y }) };
                    const P2 hi{ (std::max)({ a.x, b.x, c.x }), (std::max)({ a.y, b.y, c.y }) };
                    m_grid.Candidates(lo, hi, m_candidates);
                    if (m_candidates.empty() || !Split(tri, in, out))
                    {
                        const P2 centroid{ (a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0 };
                        emitWhole(m_grid.Inside(centroid) ? in : out);
                    }
                }
                inside = std::move(in.mesh);
                outside = std::move(out.mesh);
            }

            void BuildCaps(const StrokeCutSettings& settings, double polygonArea, float epsilon, Mesh& insideCap)
            {
                const size_t n = m_stroke.size();
                // Corner rays: the hits along each ray, paired in order, are its intervals inside the surface.
                for (uint32_t k = 0; k < n; ++k)
                {
                    std::vector<RayHit>& hits = m_rayHits[k];
                    if (hits.empty())
                    {
                        continue;
                    }
                    if (hits.size() % 2 != 0)
                    {
                        ++m_stats.oddRays;
                        continue;
                    }
                    std::sort(hits.begin(), hits.end(), [](const RayHit& x, const RayHit& y) { return x.s < y.s; });
                    for (uint32_t wedge : { static_cast<uint32_t>((k + n - 1) % n), k })
                    {
                        // A pierce point has one boundary edge on each of its two wedges; the ray interval
                        // continues it, so its direction follows from that edge.
                        std::unordered_map<PosKey, int, PosKeyHash> direction;
                        for (const CapBoundaryEdge& edge : m_wedgeEdges[wedge])
                        {
                            direction[KeyOf(edge.from)] += 1;
                            direction[KeyOf(edge.to)] -= 1;
                        }
                        for (size_t i = 0; i + 1 < hits.size(); i += 2)
                        {
                            const float* p = hits[i].position;
                            const float* q = hits[i + 1].position;
                            const auto at = [&](const float* x) {
                                auto found = direction.find(KeyOf(x));
                                return found == direction.end() ? 0 : found->second;
                            };
                            int flow = at(p);
                            if (flow == 0)
                            {
                                flow = -at(q);
                            }
                            if (flow == 0)
                            {
                                continue;
                            }
                            CapBoundaryEdge edge;
                            // flow < 0: an edge ends at p, so the boundary goes on p -> q.
                            const float* from = flow < 0 ? p : q;
                            const float* to = flow < 0 ? q : p;
                            std::copy(from, from + 3, edge.from);
                            std::copy(to, to + 3, edge.to);
                            m_wedgeEdges[wedge].push_back(edge);
                        }
                    }
                }

                for (uint32_t j = 0; j < n; ++j)
                {
                    if (m_wedgeEdges[j].empty())
                    {
                        continue;
                    }
                    // Which side of the wedge plane the cone's inside is: a point just inside the polygon edge.
                    const P2& s0 = m_stroke[j];
                    const P2& s1 = m_stroke[(j + 1) % n];
                    const double side = polygonArea > 0.0 ? 1.0 : -1.0;
                    const P2 probe{ 0.5 * (s0.x + s1.x) - (s1.y - s0.y) * 1e-3 * side, 0.5 * (s0.y + s1.y) + (s1.x - s0.x) * 1e-3 * side };
                    const double interior = Dot(m_frame.Ray(probe), m_wedgeNormals[j]) > 0.0 ? 1.0 : -1.0;
                    const float normal[3] = { static_cast<float>(m_wedgeNormals[j].x), static_cast<float>(m_wedgeNormals[j].y),
                                              static_cast<float>(m_wedgeNormals[j].z) };
                    // The inside part's cap faces out of the cone.
                    BuildPlanarCap(m_wedgeEdges[j], normal, static_cast<float>(-interior), settings.capUvScale, epsilon,
                                   insideCap, m_stats.cut);
                }
            }

        private:
            uint32_t AddPierce(const uint32_t tri[3], uint32_t corner, bool& ok)
            {
                for (uint32_t i = 3; i < m_nodes.size(); ++i)
                {
                    if (m_nodes[i].kind == NodeKind::Pierce && m_nodes[i].corner == corner)
                    {
                        return i;
                    }
                }
                const Mesh& mesh = *m_mesh;
                const D3 p0 = ToD3(mesh.vertices[tri[0]].position);
                const D3 p1 = ToD3(mesh.vertices[tri[1]].position);
                const D3 p2 = ToD3(mesh.vertices[tri[2]].position);
                const D3 normal = Cross(p1 - p0, p2 - p0);
                const D3& ray = m_rays[corner];
                const double denominator = Dot(normal, ray);
                Node node;
                node.kind = NodeKind::Pierce;
                node.corner = corner;
                if (denominator == 0.0)
                {
                    ok = false;
                    m_nodes.push_back(node);
                    return static_cast<uint32_t>(m_nodes.size() - 1);
                }
                node.rayS = Dot(normal, p0 - m_frame.eye) / denominator;
                const D3 x = m_frame.eye + ray * node.rayS;
                double w[3] = { Dot(normal, Cross(p1 - x, p2 - x)), Dot(normal, Cross(p2 - x, p0 - x)),
                                Dot(normal, Cross(p0 - x, p1 - x)) };
                double sum = 0.0;
                for (double& weight : w)
                {
                    weight = (std::max)(weight, 0.0);
                    sum += weight;
                }
                for (double& weight : w)
                {
                    weight = sum > 0.0 ? weight / sum : 1.0 / 3.0;
                }
                Vertex& v = node.vertex;
                for (int k = 0; k < 3; ++k)
                {
                    const Vertex& corner3 = mesh.vertices[tri[k]];
                    for (int c = 0; c < 3; ++c)
                    {
                        v.normal[c] += static_cast<float>(w[k]) * corner3.normal[c];
                    }
                    for (int c = 0; c < 4; ++c)
                    {
                        v.color[c] += static_cast<float>(w[k]) * corner3.color[c];
                    }
                    for (int c = 0; c < 2; ++c)
                    {
                        v.uv[c] += static_cast<float>(w[k]) * corner3.uv[c];
                    }
                }
                const float length = std::sqrt(Dot3(v.normal, v.normal));
                if (length > 0.0f)
                {
                    for (float& c : v.normal)
                    {
                        c /= length;
                    }
                }
                v.position[0] = static_cast<float>(x.x);
                v.position[1] = static_cast<float>(x.y);
                v.position[2] = static_cast<float>(x.z);
                m_nodes.push_back(node);
                return static_cast<uint32_t>(m_nodes.size() - 1);
            }

            // Splits one triangle along the stroke; false (nothing emitted) when it is not crossed or the
            // crossings do not chain up.
            bool Split(const uint32_t tri[3], PartBuilder& in, PartBuilder& out)
            {
                const Mesh& mesh = *m_mesh;
                const size_t n = m_stroke.size();
                m_nodes.clear();
                for (int k = 0; k < 3; ++k)
                {
                    Node node;
                    node.kind = NodeKind::Corner;
                    node.source = tri[k];
                    node.vertex = mesh.vertices[tri[k]];
                    m_nodes.push_back(node);
                }

                struct Crossing
                {
                    int edge;
                    double along;  // from the edge's first corner, in triangle order
                    uint32_t segment;
                    double v;
                    uint32_t node;
                };
                std::vector<Crossing> crossings;
                for (int e = 0; e < 3; ++e)
                {
                    const uint32_t a = tri[e];
                    const uint32_t b = tri[(e + 1) % 3];
                    uint32_t p = a;
                    uint32_t q = b;
                    if (PositionLess(mesh.vertices[q], mesh.vertices[p]))
                    {
                        std::swap(p, q);
                    }
                    else if (!PositionLess(mesh.vertices[p], mesh.vertices[q]))
                    {
                        continue;  // zero-length edge
                    }
                    for (uint32_t j : m_candidates)
                    {
                        double u = 0.0;
                        double v = 0.0;
                        if (!SegmentCross(m_projected[p], m_projected[q], m_stroke[j], m_stroke[(j + 1) % n], u, v))
                        {
                            continue;
                        }
                        // 3D point from the wedge plane (perspective: u along the image is not t along the edge).
                        const D3 pp = ToD3(mesh.vertices[p].position);
                        const D3 pq = ToD3(mesh.vertices[q].position);
                        const double dp = Dot(m_wedgeNormals[j], pp - m_frame.eye);
                        const double dq = Dot(m_wedgeNormals[j], pq - m_frame.eye);
                        double t = dp != dq ? dp / (dp - dq) : u;
                        t = (std::clamp)(t, 0.0, 1.0);
                        Node node;
                        node.kind = NodeKind::Edge;
                        node.edge = EdgeNodeKey{ p, q, j };
                        node.vertex = LerpVertex(mesh.vertices[p], mesh.vertices[q], static_cast<float>(t));
                        m_nodes.push_back(node);
                        crossings.push_back(Crossing{ e, p == a ? u : 1.0 - u, j, v, static_cast<uint32_t>(m_nodes.size() - 1) });
                    }
                }

                // Walk the polygon through the candidate edges: a crossing toggles inside / outside the
                // triangle, a corner reached while inside is a pierce point.
                std::vector<uint32_t> order(crossings.size());
                for (uint32_t i = 0; i < order.size(); ++i)
                {
                    order[i] = i;
                }
                std::sort(order.begin(), order.end(), [&](uint32_t x, uint32_t y) {
                    return crossings[x].segment != crossings[y].segment ? crossings[x].segment < crossings[y].segment
                                                                       : crossings[x].v < crossings[y].v;
                });
                const auto isCandidate = [&](uint32_t j) { return std::binary_search(m_candidates.begin(), m_candidates.end(), j); };
                uint32_t start = NONE;
                for (uint32_t j : m_candidates)
                {
                    if (!isCandidate(static_cast<uint32_t>((j + n - 1) % n)))
                    {
                        start = j;
                        break;
                    }
                }
                bool startInside = false;
                if (start == NONE)
                {
                    // Every edge is a candidate: parity of a fixed far segment from corner 0 against the edges.
                    start = 0;
                    int count = 0;
                    for (int e = 0; e < 3; ++e)
                    {
                        uint32_t p = tri[e];
                        uint32_t q = tri[(e + 1) % 3];
                        if (PositionLess(mesh.vertices[q], mesh.vertices[p]))
                        {
                            std::swap(p, q);
                        }
                        double u = 0.0;
                        double v = 0.0;
                        count += SegmentCross(m_projected[p], m_projected[q], m_stroke[0], m_parityFar, u, v) ? 1 : 0;
                    }
                    startInside = (count % 2) == 1;
                }
                if (crossings.empty() && !startInside)
                {
                    return false;
                }

                bool ok = true;
                std::vector<Chain> chains;
                Chain current;
                bool inside = startInside;
                bool currentIsFirst = startInside;  // the open chain began at the start corner
                size_t firstChain = NONE;
                if (inside)
                {
                    current.nodes.push_back(AddPierce(tri, start, ok));
                }
                size_t crossingCursor = 0;
                // Crossings sorted by segment; rotate so the walk starts at `start`.
                std::vector<uint32_t> walk;
                walk.reserve(m_candidates.size());
                for (uint32_t j : m_candidates)
                {
                    if (j >= start)
                    {
                        walk.push_back(j);
                    }
                }
                for (uint32_t j : m_candidates)
                {
                    if (j < start)
                    {
                        walk.push_back(j);
                    }
                }
                uint32_t expected = start;
                for (uint32_t j : walk)
                {
                    if (j != expected && inside)
                    {
                        ok = false;  // left the candidate run while inside the triangle
                        break;
                    }
                    // This segment's crossings, in v order.
                    crossingCursor = static_cast<size_t>(std::lower_bound(order.begin(), order.end(), j, [&](uint32_t x, uint32_t value) {
                                         return crossings[x].segment < value;
                                     }) - order.begin());
                    for (size_t i = crossingCursor; i < order.size() && crossings[order[i]].segment == j; ++i)
                    {
                        const uint32_t node = crossings[order[i]].node;
                        if (!inside)
                        {
                            current = Chain{};
                            current.nodes.push_back(node);
                            inside = true;
                            currentIsFirst = false;
                        }
                        else
                        {
                            current.nodes.push_back(node);
                            current.links.push_back(j);
                            if (currentIsFirst)
                            {
                                firstChain = chains.size();
                            }
                            chains.push_back(std::move(current));
                            current = Chain{};
                            inside = false;
                            currentIsFirst = false;
                        }
                    }
                    const uint32_t next = static_cast<uint32_t>((j + 1) % n);
                    if (inside)
                    {
                        current.nodes.push_back(AddPierce(tri, next, ok));
                        current.links.push_back(j);
                    }
                    expected = next;
                }
                if (ok && expected != start && inside)
                {
                    ok = false;
                }
                if (ok && inside != startInside)
                {
                    ok = false;
                }
                bool loop = false;
                if (ok && inside)
                {
                    // Back at the start corner while inside: close the loop, or join the first open chain.
                    if (firstChain == NONE)
                    {
                        current.nodes.pop_back();  // the start pierce, listed twice
                        loop = true;
                        chains.push_back(std::move(current));
                    }
                    else
                    {
                        Chain& first = chains[firstChain];
                        Chain merged = std::move(current);
                        merged.nodes.insert(merged.nodes.end(), first.nodes.begin() + 1, first.nodes.end());
                        merged.links.insert(merged.links.end(), first.links.begin(), first.links.end());
                        first = std::move(merged);
                    }
                }
                if (!ok || chains.empty())
                {
                    if (!ok)
                    {
                        ++m_stats.failedTriangles;
                    }
                    return false;
                }

                // Triangle frame (counter-clockwise in triangle order).
                const D3 p0 = ToD3(mesh.vertices[tri[0]].position);
                const D3 p1 = ToD3(mesh.vertices[tri[1]].position);
                const D3 p2 = ToD3(mesh.vertices[tri[2]].position);
                D3 normal = Cross(p1 - p0, p2 - p0);
                const double normalLength = Length(normal);
                D3 axisU = p1 - p0;
                const double edgeLength = Length(axisU);
                if (!(normalLength > 0.0) || !(edgeLength > 0.0))
                {
                    return false;  // degenerate: kept whole
                }
                normal = normal * (1.0 / normalLength);
                axisU = axisU * (1.0 / edgeLength);
                const D3 axisV = Cross(normal, axisU);
                std::vector<Point2> points(m_nodes.size());
                for (size_t i = 0; i < m_nodes.size(); ++i)
                {
                    const D3 d = ToD3(m_nodes[i].vertex.position) - p0;
                    points[i] = Point2{ Dot(d, axisU), Dot(d, axisV) };
                }

                std::unordered_map<uint64_t, uint32_t> linkWedge;
                for (const Chain& chain : chains)
                {
                    const size_t links = chain.nodes.size() - (loop ? 0 : 1);
                    for (size_t i = 0; i < links; ++i)
                    {
                        linkWedge[LinkKey(chain.nodes[i], chain.nodes[(i + 1) % chain.nodes.size()])] =
                            i < chain.links.size() ? chain.links[i] : chain.links.back();
                    }
                }

                // Boundary: corners and edge crossings in triangle order.
                Polygon boundary;
                for (int e = 0; e < 3; ++e)
                {
                    boundary.outer.push_back(static_cast<uint32_t>(e));
                    std::vector<const Crossing*> onEdge;
                    for (const Crossing& crossing : crossings)
                    {
                        if (crossing.edge == e)
                        {
                            onEdge.push_back(&crossing);
                        }
                    }
                    std::sort(onEdge.begin(), onEdge.end(), [](const Crossing* x, const Crossing* y) { return x->along < y->along; });
                    for (const Crossing* crossing : onEdge)
                    {
                        boundary.outer.push_back(crossing->node);
                    }
                }
                std::vector<Polygon> polygons{ boundary };
                if (loop)
                {
                    std::vector<uint32_t> ring = chains.front().nodes;
                    if (SignedArea(ring, points) < 0.0)
                    {
                        std::reverse(ring.begin(), ring.end());
                    }
                    polygons.front().hole.assign(ring.rbegin(), ring.rend());
                    polygons.push_back(Polygon{ ring, {} });
                }
                else
                {
                    for (const Chain& chain : chains)
                    {
                        const uint32_t a = chain.nodes.front();
                        const uint32_t b = chain.nodes.back();
                        size_t owner = NONE;
                        for (size_t i = 0; i < polygons.size() && owner == NONE; ++i)
                        {
                            const std::vector<uint32_t>& outer = polygons[i].outer;
                            if (std::find(outer.begin(), outer.end(), a) != outer.end()
                                && std::find(outer.begin(), outer.end(), b) != outer.end())
                            {
                                owner = i;
                            }
                        }
                        if (owner == NONE || a == b)
                        {
                            ++m_stats.failedTriangles;
                            return false;
                        }
                        std::vector<uint32_t> outer = polygons[owner].outer;
                        std::rotate(outer.begin(), std::find(outer.begin(), outer.end(), a), outer.end());
                        const size_t ib = static_cast<size_t>(std::find(outer.begin(), outer.end(), b) - outer.begin());
                        // outer = [a, x.., b, y..]; the chain runs a -> c.. -> b through the inside.
                        Polygon first;
                        first.outer.assign(outer.begin(), outer.begin() + ib + 1);
                        first.outer.insert(first.outer.end(), chain.nodes.rbegin() + 1, chain.nodes.rend() - 1);
                        Polygon second;
                        second.outer.assign(outer.begin() + ib, outer.end());
                        second.outer.push_back(a);
                        second.outer.insert(second.outer.end(), chain.nodes.begin() + 1, chain.nodes.end() - 1);
                        polygons[owner] = std::move(first);
                        polygons.push_back(std::move(second));
                    }
                }

                ++m_stats.cut.cutTriangles;
                std::vector<uint32_t> outIndex[2] = { std::vector<uint32_t>(m_nodes.size(), NONE),
                                                      std::vector<uint32_t>(m_nodes.size(), NONE) };
                std::vector<uint32_t> triangles;
                for (const Polygon& polygon : polygons)
                {
                    std::vector<uint32_t> ring = polygon.outer;
                    if (!polygon.hole.empty())
                    {
                        BridgeHole(ring, polygon.hole, points);
                    }
                    triangles.clear();
                    EarClip(ring, points, m_areaEpsilon, triangles, m_stats.cut.forcedEars);
                    if (triangles.empty())
                    {
                        continue;
                    }
                    // Sort the piece by the image point of its largest triangle's centroid.
                    size_t best = 0;
                    double bestArea = -1.0;
                    for (size_t i = 0; i + 2 < triangles.size(); i += 3)
                    {
                        const double area = std::abs(Cross2(points[triangles[i]], points[triangles[i + 1]], points[triangles[i + 2]]));
                        if (area > bestArea)
                        {
                            bestArea = area;
                            best = i;
                        }
                    }
                    const D3 centroid = (ToD3(m_nodes[triangles[best]].vertex.position) + ToD3(m_nodes[triangles[best + 1]].vertex.position)
                                         + ToD3(m_nodes[triangles[best + 2]].vertex.position)) * (1.0 / 3.0);
                    P2 image;
                    double depth = 0.0;
                    const bool isInside = m_frame.Project(centroid, 0.0, image, depth) && m_grid.Inside(image);
                    PartBuilder& builder = isInside ? in : out;
                    std::vector<uint32_t>& local = outIndex[isInside ? 0 : 1];
                    for (uint32_t node : triangles)
                    {
                        if (local[node] == NONE)
                        {
                            const Node& source = m_nodes[node];
                            switch (source.kind)
                            {
                            case NodeKind::Corner: local[node] = builder.Source(mesh, source.source); break;
                            case NodeKind::Edge: local[node] = builder.Edge(source.edge, source.vertex); break;
                            case NodeKind::Pierce: local[node] = builder.Add(source.vertex); break;
                            }
                        }
                        builder.mesh.indices.push_back(local[node]);
                    }
                    if (isInside)
                    {
                        // Its boundary edges along the stroke bound the caps of their wedges.
                        for (const std::vector<uint32_t>* cycle : { &polygon.outer, &polygon.hole })
                        {
                            for (size_t i = 0; i < cycle->size(); ++i)
                            {
                                const uint32_t u = (*cycle)[i];
                                const uint32_t v = (*cycle)[(i + 1) % cycle->size()];
                                auto wedge = linkWedge.find(LinkKey(u, v));
                                if (wedge == linkWedge.end())
                                {
                                    continue;
                                }
                                CapBoundaryEdge edge;
                                std::copy(m_nodes[u].vertex.position, m_nodes[u].vertex.position + 3, edge.from);
                                std::copy(m_nodes[v].vertex.position, m_nodes[v].vertex.position + 3, edge.to);
                                m_wedgeEdges[wedge->second].push_back(edge);
                            }
                        }
                    }
                }
                for (const Node& node : m_nodes)
                {
                    if (node.kind == NodeKind::Pierce)
                    {
                        RayHit hit;
                        hit.s = node.rayS;
                        std::copy(node.vertex.position, node.vertex.position + 3, hit.position);
                        m_rayHits[node.corner].push_back(hit);
                        ++m_stats.pierces;
                    }
                }
                return true;
            }

            const Frame& m_frame;
            const std::vector<P2>& m_stroke;
            const SegmentGrid& m_grid;
            const std::vector<D3>& m_rays;
            const std::vector<D3>& m_wedgeNormals;
            double m_behindDepth;
            double m_areaEpsilon;
            P2 m_parityFar;
            StrokeCutStats& m_stats;
            std::vector<std::vector<RayHit>> m_rayHits;
            std::vector<std::vector<CapBoundaryEdge>> m_wedgeEdges;

            const Mesh* m_mesh = nullptr;
            std::vector<P2> m_projected;
            std::vector<double> m_depth;
            std::vector<uint32_t> m_candidates;
            std::vector<Node> m_nodes;
        };
    }

    bool ProjectToStroke(const StrokeCutter& cutter, const float p[3], float out[2])
    {
        Frame frame;
        P2 image;
        double depth = 0.0;
        if (!frame.Init(cutter) || !frame.Project(ToD3(p), 0.0, image, depth))
        {
            return false;
        }
        out[0] = static_cast<float>(image.x);
        out[1] = static_cast<float>(image.y);
        return true;
    }

    bool StrokeProjectedBounds(const std::vector<const Mesh*>& meshes, const StrokeCutter& cutter, float outMin[2],
                               float outMax[2])
    {
        Frame frame;
        if (!frame.Init(cutter))
        {
            return false;
        }
        bool any = false;
        for (const Mesh* mesh : meshes)
        {
            if (mesh == nullptr)
            {
                continue;
            }
            for (const Vertex& vertex : mesh->vertices)
            {
                P2 image;
                double depth = 0.0;
                if (!frame.Project(ToD3(vertex.position), 0.0, image, depth))
                {
                    continue;
                }
                const float x = static_cast<float>(image.x);
                const float y = static_cast<float>(image.y);
                outMin[0] = any ? (std::min)(outMin[0], x) : x;
                outMin[1] = any ? (std::min)(outMin[1], y) : y;
                outMax[0] = any ? (std::max)(outMax[0], x) : x;
                outMax[1] = any ? (std::max)(outMax[1], y) : y;
                any = true;
            }
        }
        return any;
    }

    bool CloseOpenStroke(const std::vector<float>& open, const float boundsMin[2], const float boundsMax[2],
                         std::vector<float>& outClosed)
    {
        const std::vector<P2> points = CleanPolygon(open, false);
        if (points.size() < 2)
        {
            return false;
        }
        P2 lo{ boundsMin[0], boundsMin[1] };
        P2 hi{ boundsMax[0], boundsMax[1] };
        for (const P2& p : points)
        {
            lo = P2{ (std::min)(lo.x, p.x), (std::min)(lo.y, p.y) };
            hi = P2{ (std::max)(hi.x, p.x), (std::max)(hi.y, p.y) };
        }
        const P2 centre{ 0.5 * (lo.x + hi.x), 0.5 * (lo.y + hi.y) };
        // Past this radius nothing in the box is hit, so the closing arc and the radial joins stay clear of it.
        const double radius = (std::max)(1.5 * std::hypot(hi.x - lo.x, hi.y - lo.y) * 0.5, 1e-6);
        const auto extend = [&](const P2& end, const P2& before) {
            double dx = end.x - before.x;
            double dy = end.y - before.y;
            const double length = std::hypot(dx, dy);
            dx /= length;
            dy /= length;
            const double reach = std::hypot(end.x - centre.x, end.y - centre.y) + 2.0 * radius;
            return P2{ end.x + dx * reach, end.y + dy * reach };
        };
        const P2 startOut = extend(points.front(), points[1]);
        const P2 endOut = extend(points.back(), points[points.size() - 2]);
        const double arcRadius = (std::max)(std::hypot(startOut.x - centre.x, startOut.y - centre.y),
                                            std::hypot(endOut.x - centre.x, endOut.y - centre.y));
        const double endAngle = std::atan2(endOut.y - centre.y, endOut.x - centre.x);
        const double startAngle = std::atan2(startOut.y - centre.y, startOut.x - centre.x);
        double sweep = startAngle - endAngle;
        while (sweep <= 0.0)
        {
            sweep += 2.0 * 3.14159265358979323846;
        }
        std::vector<P2> closed = points;
        closed.push_back(endOut);
        const int steps = (std::max)(1, static_cast<int>(std::ceil(sweep / (3.14159265358979323846 / 18.0))));
        // An arc end that lands (up to cos/sin rounding) on endOut / startOut is left out: a near copy
        // made the closed polygon touch itself.
        const double sameDistance = arcRadius * 1e-9;
        for (int i = 0; i <= steps; ++i)
        {
            const double angle = endAngle + sweep * i / steps;
            const P2 p{ centre.x + arcRadius * std::cos(angle), centre.y + arcRadius * std::sin(angle) };
            const P2& end = i == 0 ? endOut : startOut;
            if ((i == 0 || i == steps) && std::hypot(p.x - end.x, p.y - end.y) <= sameDistance)
            {
                continue;
            }
            closed.push_back(p);
        }
        closed.push_back(startOut);
        outClosed.clear();
        for (const P2& p : closed)
        {
            if (!outClosed.empty() && outClosed[outClosed.size() - 2] == static_cast<float>(p.x)
                && outClosed.back() == static_cast<float>(p.y))
            {
                continue;
            }
            outClosed.push_back(static_cast<float>(p.x));
            outClosed.push_back(static_cast<float>(p.y));
        }
        return true;
    }

    bool StrokeSelfIntersects(const std::vector<float>& closed)
    {
        const std::vector<P2> points = CleanPolygon(closed, true);
        if (points.size() < 4)
        {
            return false;
        }
        SegmentGrid grid;
        grid.Build(points);
        return SelfIntersects(points, grid);
    }

    bool CutMeshesByStroke(const std::vector<const Mesh*>& meshes, const StrokeCutter& cutter,
                           const StrokeCutSettings& settings, StrokeCutResult& out)
    {
        out = StrokeCutResult{};
        out.insideCap = MakeEmptyMesh();
        out.outsideCap = MakeEmptyMesh();
        const auto fail = [&](const char* why) {
            out.error = why;
            return false;
        };

        Frame frame;
        if (!frame.Init(cutter))
        {
            return fail("the view vectors are degenerate");
        }
        std::vector<P2> stroke = CleanPolygon(cutter.points, true);
        if (stroke.size() < 3)
        {
            return fail("the stroke needs at least 3 distinct points");
        }
        double area = PolygonArea(stroke);
        if (area == 0.0)
        {
            return fail("the stroke encloses no area");
        }
        // Everything below assumes a counter-clockwise stroke (a clockwise one left the caps open).
        if (area < 0.0)
        {
            std::reverse(stroke.begin(), stroke.end());
            area = -area;
        }
        SegmentGrid grid;
        grid.Build(stroke);
        if (SelfIntersects(stroke, grid))
        {
            return fail("the stroke crosses itself");
        }
        const size_t n = stroke.size();
        std::vector<D3> rays(n);
        for (size_t k = 0; k < n; ++k)
        {
            rays[k] = frame.Ray(stroke[k]);
        }
        std::vector<D3> wedgeNormals(n);
        for (size_t j = 0; j < n; ++j)
        {
            const D3 normal = Cross(rays[j], rays[(j + 1) % n]);
            const double length = Length(normal);
            if (!(length > 0.0))
            {
                return fail("two stroke points give the same ray");
            }
            wedgeNormals[j] = normal * (1.0 / length);
        }

        // Scale, and how far in front of the eye the model reaches.
        bool any = false;
        float boundsMin[3] = { 0, 0, 0 };
        float boundsMax[3] = { 0, 0, 0 };
        double maxDepth = 0.0;
        for (const Mesh* mesh : meshes)
        {
            if (mesh == nullptr)
            {
                continue;
            }
            for (const Vertex& vertex : mesh->vertices)
            {
                for (int k = 0; k < 3; ++k)
                {
                    boundsMin[k] = any ? (std::min)(boundsMin[k], vertex.position[k]) : vertex.position[k];
                    boundsMax[k] = any ? (std::max)(boundsMax[k], vertex.position[k]) : vertex.position[k];
                }
                maxDepth = any ? (std::max)(maxDepth, frame.Depth(ToD3(vertex.position))) : frame.Depth(ToD3(vertex.position));
                any = true;
            }
        }
        if (!any)
        {
            return fail("no vertices");
        }
        if (!(maxDepth > 0.0))
        {
            return fail("the model is behind the view");
        }
        const float extent[3] = { boundsMax[0] - boundsMin[0], boundsMax[1] - boundsMin[1], boundsMax[2] - boundsMin[2] };
        const float epsilon = (std::max)(std::sqrt(Dot3(extent, extent)), 1e-30f) * 1e-6f;
        // Triangles reaching behind this depth are outside; a near plane at twice it splits those that straddle.
        const double behindDepth = maxDepth * 1e-6;
        const double nearDepth = maxDepth * 2e-6;

        // Far end of the parity test from corner 0: past the polygon and every projected vertex in front.
        P2 lo = stroke.front();
        P2 hi = stroke.front();
        for (const P2& p : stroke)
        {
            lo = P2{ (std::min)(lo.x, p.x), (std::min)(lo.y, p.y) };
            hi = P2{ (std::max)(hi.x, p.x), (std::max)(hi.y, p.y) };
        }
        float imageMin[2];
        float imageMax[2];
        if (StrokeProjectedBounds(meshes, cutter, imageMin, imageMax))
        {
            lo = P2{ (std::min)(lo.x, static_cast<double>(imageMin[0])), (std::min)(lo.y, static_cast<double>(imageMin[1])) };
            hi = P2{ (std::max)(hi.x, static_cast<double>(imageMax[0])), (std::max)(hi.y, static_cast<double>(imageMax[1])) };
        }
        const double reach = 4.0 * (std::hypot(hi.x - lo.x, hi.y - lo.y) + std::abs(stroke[0].x) + std::abs(stroke[0].y)) + 1.0;
        // A slope no polygon edge is likely to share.
        const P2 parityFar{ stroke[0].x + reach, stroke[0].y + reach * 0.0001234567 };

        StrokeCutContext context(frame, stroke, grid, rays, wedgeNormals, behindDepth, epsilon, parityFar, out.stats);
        out.inside.resize(meshes.size());
        out.outside.resize(meshes.size());
        for (size_t i = 0; i < meshes.size(); ++i)
        {
            out.inside[i] = MakeEmptyMesh();
            out.outside[i] = MakeEmptyMesh();
            if (meshes[i] == nullptr || TriangleIndexCount(*meshes[i]) == 0)
            {
                continue;
            }
            const Mesh* front = meshes[i];
            MeshSliceResult nearSplit;
            bool straddles = false;
            for (const Vertex& vertex : front->vertices)
            {
                if (frame.Depth(ToD3(vertex.position)) <= nearDepth)
                {
                    straddles = true;
                    break;
                }
            }
            if (straddles)
            {
                // depth = (p - eye) . depthAxis; its tolerance is a quarter of the gap to behindDepth.
                const double axisLength = Length(frame.depthAxis);
                SlicePlane plane;
                plane.normal[0] = static_cast<float>(frame.depthAxis.x / axisLength);
                plane.normal[1] = static_cast<float>(frame.depthAxis.y / axisLength);
                plane.normal[2] = static_cast<float>(frame.depthAxis.z / axisLength);
                plane.distance = static_cast<float>((Dot(frame.eye, frame.depthAxis) + nearDepth) / axisLength);
                MeshSliceSettings nearSettings;
                nearSettings.caps = false;
                nearSettings.planeEpsilon = (std::max)(static_cast<float>(0.25 * (nearDepth - behindDepth) / axisLength), 1e-30f);
                if (SliceMesh(*front, plane, nearSettings, nearSplit))
                {
                    AppendMesh(out.outside[i], nearSplit.negative);
                    out.stats.behindTriangles += static_cast<uint32_t>(nearSplit.negative.indices.size() / 3);
                    front = &nearSplit.positive;
                }
            }
            Mesh inside;
            Mesh outside;
            context.Process(*front, inside, outside);
            AppendMesh(out.inside[i], inside);
            AppendMesh(out.outside[i], outside);
        }

        if (settings.caps)
        {
            context.BuildCaps(settings, area, epsilon, out.insideCap);
            out.outsideCap.vertices = out.insideCap.vertices;
            for (Vertex& vertex : out.outsideCap.vertices)
            {
                for (float& c : vertex.normal)
                {
                    c = -c;
                }
            }
            for (size_t t = 0; t + 2 < out.insideCap.indices.size(); t += 3)
            {
                out.outsideCap.indices.insert(out.outsideCap.indices.end(),
                                              { out.insideCap.indices[t], out.insideCap.indices[t + 2], out.insideCap.indices[t + 1] });
            }
        }
        return true;
    }
}
