#include "Renderer/Lightmap/LightmapTexelBake.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace SasamiEngine::inline Renderer::Lightmap
{
    namespace
    {
        struct Uv
        {
            double x;
            double y;
        };

        void SetError(std::string* outError, const std::string& text)
        {
            if (outError)
                *outError = text;
        }

        void Cross(const float a[3], const float b[3], float out[3])
        {
            out[0] = a[1] * b[2] - a[2] * b[1];
            out[1] = a[2] * b[0] - a[0] * b[2];
            out[2] = a[0] * b[1] - a[1] * b[0];
        }

        // Normal matrix for row vectors: n' = n * (A^-1)^T = n * cof(A) / det(A), with the cofactor
        // rows a1 x a2, a2 x a0, a0 x a1 of the upper 3x3 rows a0..a2.
        void BuildNormalMatrix(const float m[16], float out[9])
        {
            const float a0[3] = { m[0], m[1], m[2] };
            const float a1[3] = { m[4], m[5], m[6] };
            const float a2[3] = { m[8], m[9], m[10] };
            Cross(a1, a2, &out[0]);
            Cross(a2, a0, &out[3]);
            Cross(a0, a1, &out[6]);
            const float det = a0[0] * out[0] + a0[1] * out[1] + a0[2] * out[2];
            const float invDet = det != 0.0f ? 1.0f / det : 1.0f;
            for (int i = 0; i < 9; ++i)
                out[i] *= invDet;
        }

        void TransformPoint(const float m[16], const float p[3], double out[3])
        {
            for (int c = 0; c < 3; ++c)
                out[c] = static_cast<double>(p[0]) * m[c] + static_cast<double>(p[1]) * m[4 + c]
                       + static_cast<double>(p[2]) * m[8 + c] + m[12 + c];
        }

        void TransformNormal(const float n3[9], const float n[3], double out[3])
        {
            for (int c = 0; c < 3; ++c)
                out[c] = static_cast<double>(n[0]) * n3[c] + static_cast<double>(n[1]) * n3[3 + c]
                       + static_cast<double>(n[2]) * n3[6 + c];
        }

        // Edge function of the directed edge a -> b at p. Evaluated with the endpoints in a fixed
        // (lexicographic) order and negated for the other direction, so the two triangles sharing
        // an edge get exactly opposite values and the tie rule below is consistent between them.
        double EdgeFunction(const Uv& a, const Uv& b, const Uv& p, bool& outFlipped)
        {
            const bool swap = (b.x < a.x) || (b.x == a.x && b.y < a.y);
            const Uv& s = swap ? b : a;
            const Uv& e = swap ? a : b;
            const double value = (e.x - s.x) * (p.y - s.y) - (e.y - s.y) * (p.x - s.x);
            outFlipped = swap;
            return swap ? -value : value;
        }

        // Inside test for a counter-clockwise triangle (positive area): w > 0, or w == 0 on edges
        // whose direction is "owning". A shared edge is walked in opposite directions by its two
        // triangles, so exactly one of them owns a centre lying on it.
        bool EdgeOwnsTie(const Uv& a, const Uv& b)
        {
            const double dx = b.x - a.x;
            const double dy = b.y - a.y;
            return dy > 0.0 || (dy == 0.0 && dx < 0.0);
        }
    }

    bool BakeLightmapTexels(const std::vector<LightmapUnwrapInput>& inputs,
                            const LightmapAtlasLayout& layout,
                            const LightmapTexelBakeSettings& settings,
                            LightmapTexelBake& outBake,
                            std::string* outError)
    {
        outBake = {};
        if (inputs.size() != layout.meshes.size() || layout.width == 0 || layout.height == 0) {
            SetError(outError, "inputs and layout do not match");
            return false;
        }

        const uint32_t width = layout.width;
        const uint32_t height = layout.height;
        const size_t texelCount = static_cast<size_t>(width) * height;
        outBake.width = width;
        outBake.height = height;
        outBake.position.assign(texelCount * 3, 0.0f);
        outBake.normal.assign(texelCount * 3, 0.0f);
        outBake.mesh.assign(texelCount, LightmapTexelBake::INVALID);
        outBake.triangle.assign(texelCount, LightmapTexelBake::INVALID);
        outBake.state.assign(texelCount, LightmapTexelState::Empty);

        for (size_t meshIndex = 0; meshIndex < inputs.size(); ++meshIndex) {
            const LightmapUnwrapInput& input = inputs[meshIndex];
            const LightmapMeshLayout& meshLayout = layout.meshes[meshIndex];
            if (!input.mesh) {
                SetError(outError, "null mesh");
                return false;
            }
            const std::vector<Vertex>& vertices = input.mesh->vertices;
            for (uint32_t source : meshLayout.sourceVertex) {
                if (source >= vertices.size()) {
                    std::ostringstream text;
                    text << "mesh " << meshIndex << " layout refers to vertex " << source << " of " << vertices.size();
                    SetError(outError, text.str());
                    return false;
                }
            }

            float normalMatrix[9];
            BuildNormalMatrix(input.objectToWorld, normalMatrix);

            const size_t triangleCount = meshLayout.indices.size() / 3;
            for (size_t tri = 0; tri < triangleCount; ++tri) {
                uint32_t corner[3];
                Uv uv[3];
                for (int k = 0; k < 3; ++k) {
                    corner[k] = meshLayout.indices[tri * 3 + k];
                    if (corner[k] >= meshLayout.sourceVertex.size()) {
                        SetError(outError, "layout index out of range");
                        return false;
                    }
                    uv[k] = { static_cast<double>(meshLayout.uv2[corner[k] * 2 + 0]) * width,
                              static_cast<double>(meshLayout.uv2[corner[k] * 2 + 1]) * height };
                }

                double area = (uv[1].x - uv[0].x) * (uv[2].y - uv[0].y) - (uv[1].y - uv[0].y) * (uv[2].x - uv[0].x);
                if (std::abs(area) < 1e-12) {
                    ++outBake.degenerateTriangles;
                    continue;
                }
                // Make the triangle counter-clockwise so "inside" is w > 0 for all three edges.
                if (area < 0.0) {
                    std::swap(uv[1], uv[2]);
                    std::swap(corner[1], corner[2]);
                    area = -area;
                }

                double worldPos[3][3];
                double worldNrm[3][3];
                for (int k = 0; k < 3; ++k) {
                    const Vertex& v = vertices[meshLayout.sourceVertex[corner[k]]];
                    TransformPoint(input.objectToWorld, v.position, worldPos[k]);
                    TransformNormal(normalMatrix, v.normal, worldNrm[k]);
                }

                const double minX = std::min({ uv[0].x, uv[1].x, uv[2].x });
                const double maxX = std::max({ uv[0].x, uv[1].x, uv[2].x });
                const double minY = std::min({ uv[0].y, uv[1].y, uv[2].y });
                const double maxY = std::max({ uv[0].y, uv[1].y, uv[2].y });
                const int x0 = std::max(0, static_cast<int>(std::floor(minX - 0.5)));
                const int x1 = std::min(static_cast<int>(width) - 1, static_cast<int>(std::ceil(maxX - 0.5)));
                const int y0 = std::max(0, static_cast<int>(std::floor(minY - 0.5)));
                const int y1 = std::min(static_cast<int>(height) - 1, static_cast<int>(std::ceil(maxY - 0.5)));

                const bool tie0 = EdgeOwnsTie(uv[1], uv[2]);
                const bool tie1 = EdgeOwnsTie(uv[2], uv[0]);
                const bool tie2 = EdgeOwnsTie(uv[0], uv[1]);
                for (int y = y0; y <= y1; ++y) {
                    for (int x = x0; x <= x1; ++x) {
                        const Uv p{ x + 0.5, y + 0.5 };
                        bool flipped = false;
                        const double w0 = EdgeFunction(uv[1], uv[2], p, flipped);
                        const double w1 = EdgeFunction(uv[2], uv[0], p, flipped);
                        const double w2 = EdgeFunction(uv[0], uv[1], p, flipped);
                        const bool inside = (w0 > 0.0 || (w0 == 0.0 && tie0))
                                         && (w1 > 0.0 || (w1 == 0.0 && tie1))
                                         && (w2 > 0.0 || (w2 == 0.0 && tie2));
                        if (!inside)
                            continue;

                        const size_t texel = outBake.TexelIndex(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
                        if (outBake.state[texel] != LightmapTexelState::Empty) {
                            ++outBake.overlapTexels;
                            continue;
                        }

                        const double b0 = w0 / area;
                        const double b1 = w1 / area;
                        const double b2 = 1.0 - b0 - b1;
                        double n[3];
                        for (int c = 0; c < 3; ++c) {
                            outBake.position[texel * 3 + c] = static_cast<float>(
                                b0 * worldPos[0][c] + b1 * worldPos[1][c] + b2 * worldPos[2][c]);
                            n[c] = b0 * worldNrm[0][c] + b1 * worldNrm[1][c] + b2 * worldNrm[2][c];
                        }
                        double length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                        if (length < 1e-20) {
                            // Opposing vertex normals: fall back to the geometric normal.
                            const double e1[3] = { worldPos[1][0] - worldPos[0][0], worldPos[1][1] - worldPos[0][1], worldPos[1][2] - worldPos[0][2] };
                            const double e2[3] = { worldPos[2][0] - worldPos[0][0], worldPos[2][1] - worldPos[0][1], worldPos[2][2] - worldPos[0][2] };
                            n[0] = e1[1] * e2[2] - e1[2] * e2[1];
                            n[1] = e1[2] * e2[0] - e1[0] * e2[2];
                            n[2] = e1[0] * e2[1] - e1[1] * e2[0];
                            length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
                        }
                        for (int c = 0; c < 3; ++c)
                            outBake.normal[texel * 3 + c] = length > 0.0 ? static_cast<float>(n[c] / length) : 0.0f;

                        outBake.mesh[texel] = static_cast<uint32_t>(meshIndex);
                        outBake.triangle[texel] = static_cast<uint32_t>(tri);
                        outBake.state[texel] = LightmapTexelState::Covered;
                        ++outBake.coveredTexels;
                    }
                }
            }
        }

        // Gutter: each pass copies from texels filled before the pass (4-neighbours first, then
        // diagonals, fixed order), so the result does not depend on the scan order.
        static const int OFFSETS[8][2] = { { -1, 0 }, { 1, 0 }, { 0, -1 }, { 0, 1 },
                                           { -1, -1 }, { 1, -1 }, { -1, 1 }, { 1, 1 } };
        for (uint32_t pass = 0; pass < settings.dilateTexels; ++pass) {
            const std::vector<LightmapTexelState> before = outBake.state;
            uint32_t filled = 0;
            for (uint32_t y = 0; y < height; ++y) {
                for (uint32_t x = 0; x < width; ++x) {
                    const size_t texel = outBake.TexelIndex(x, y);
                    if (before[texel] != LightmapTexelState::Empty)
                        continue;
                    for (const auto& offset : OFFSETS) {
                        const int nx = static_cast<int>(x) + offset[0];
                        const int ny = static_cast<int>(y) + offset[1];
                        if (nx < 0 || ny < 0 || nx >= static_cast<int>(width) || ny >= static_cast<int>(height))
                            continue;
                        const size_t from = outBake.TexelIndex(static_cast<uint32_t>(nx), static_cast<uint32_t>(ny));
                        if (before[from] == LightmapTexelState::Empty)
                            continue;
                        for (int c = 0; c < 3; ++c) {
                            outBake.position[texel * 3 + c] = outBake.position[from * 3 + c];
                            outBake.normal[texel * 3 + c] = outBake.normal[from * 3 + c];
                        }
                        outBake.mesh[texel] = outBake.mesh[from];
                        outBake.triangle[texel] = outBake.triangle[from];
                        outBake.state[texel] = LightmapTexelState::Dilated;
                        ++filled;
                        break;
                    }
                }
            }
            outBake.dilatedTexels += filled;
            if (filled == 0)
                break;
        }
        return true;
    }
}
