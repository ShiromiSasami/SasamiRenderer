#include "Renderer/SurfaceCache/MeshCards.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace SasamiEngine::inline Renderer::SurfaceCache
{
    namespace
    {
        struct Point2
        {
            double x;
            double y;
        };

        void SetError(std::string* outError, const std::string& text)
        {
            if (outError)
                *outError = text;
        }

        void TransformPoint(const float m[16], const float p[3], double out[3])
        {
            for (int c = 0; c < 3; ++c)
                out[c] = static_cast<double>(p[0]) * m[c] + static_cast<double>(p[1]) * m[4 + c]
                       + static_cast<double>(p[2]) * m[8 + c] + m[12 + c];
        }

        double TriangleArea(const double a[3], const double b[3], const double c[3])
        {
            const double e1[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
            const double e2[3] = { c[0] - a[0], c[1] - a[1], c[2] - a[2] };
            const double x = e1[1] * e2[2] - e1[2] * e2[1];
            const double y = e1[2] * e2[0] - e1[0] * e2[2];
            const double z = e1[0] * e2[1] - e1[1] * e2[0];
            return 0.5 * std::sqrt(x * x + y * y + z * z);
        }

        // Same edge function and tie rule as the lightmap texel bake (LightmapTexelBake.cpp): the
        // endpoints are evaluated in a fixed order so two triangles sharing an edge get exactly
        // opposite values, and a centre on a shared edge goes to exactly one of them.
        double EdgeFunction(const Point2& a, const Point2& b, const Point2& p)
        {
            const bool swap = (b.x < a.x) || (b.x == a.x && b.y < a.y);
            const Point2& s = swap ? b : a;
            const Point2& e = swap ? a : b;
            const double value = (e.x - s.x) * (p.y - s.y) - (e.y - s.y) * (p.x - s.x);
            return swap ? -value : value;
        }

        bool EdgeOwnsTie(const Point2& a, const Point2& b)
        {
            const double dx = b.x - a.x;
            const double dy = b.y - a.y;
            return dy > 0.0 || (dy == 0.0 && dx < 0.0);
        }

        // Card-space coordinates of a local point: (u, v) in texels, depth in local units.
        void ToCard(const MeshCard& card, const float p[3], double& outU, double& outV, double& outDepth)
        {
            const uint32_t a = card.Axis();
            const uint32_t u = card.UAxis();
            const uint32_t v = card.VAxis();
            outU = (static_cast<double>(p[u]) - card.localMin[u]) / (static_cast<double>(card.localMax[u]) - card.localMin[u]) * card.width;
            outV = (static_cast<double>(p[v]) - card.localMin[v]) / (static_cast<double>(card.localMax[v]) - card.localMin[v]) * card.height;
            outDepth = card.Positive() ? static_cast<double>(card.localMax[a]) - p[a] : static_cast<double>(p[a]) - card.localMin[a];
        }

        void CaptureCard(const Mesh& mesh, MeshCard& card)
        {
            const size_t texelCount = static_cast<size_t>(card.width) * card.height;
            card.depth.assign(texelCount, std::numeric_limits<float>::infinity());
            card.triangle.assign(texelCount, MeshCard::INVALID);
            card.coveredTexels = 0;

            const size_t triangleCount = mesh.indices.size() / 3;
            for (size_t tri = 0; tri < triangleCount; ++tri) {
                Point2 q[3];
                double depth[3];
                for (int k = 0; k < 3; ++k)
                    ToCard(card, mesh.vertices[mesh.indices[tri * 3 + k]].position, q[k].x, q[k].y, depth[k]);

                double area = (q[1].x - q[0].x) * (q[2].y - q[0].y) - (q[1].y - q[0].y) * (q[2].x - q[0].x);
                if (std::abs(area) < 1e-12)
                    continue; // seen edge-on from this card
                if (area < 0.0) {
                    std::swap(q[1], q[2]);
                    std::swap(depth[1], depth[2]);
                    area = -area;
                }

                const int x0 = std::max(0, static_cast<int>(std::floor(std::min({ q[0].x, q[1].x, q[2].x }) - 0.5)));
                const int x1 = std::min(static_cast<int>(card.width) - 1, static_cast<int>(std::ceil(std::max({ q[0].x, q[1].x, q[2].x }) - 0.5)));
                const int y0 = std::max(0, static_cast<int>(std::floor(std::min({ q[0].y, q[1].y, q[2].y }) - 0.5)));
                const int y1 = std::min(static_cast<int>(card.height) - 1, static_cast<int>(std::ceil(std::max({ q[0].y, q[1].y, q[2].y }) - 0.5)));

                const bool tie0 = EdgeOwnsTie(q[1], q[2]);
                const bool tie1 = EdgeOwnsTie(q[2], q[0]);
                const bool tie2 = EdgeOwnsTie(q[0], q[1]);
                for (int y = y0; y <= y1; ++y) {
                    for (int x = x0; x <= x1; ++x) {
                        const Point2 p{ x + 0.5, y + 0.5 };
                        const double w0 = EdgeFunction(q[1], q[2], p);
                        const double w1 = EdgeFunction(q[2], q[0], p);
                        const double w2 = EdgeFunction(q[0], q[1], p);
                        const bool inside = (w0 > 0.0 || (w0 == 0.0 && tie0))
                                         && (w1 > 0.0 || (w1 == 0.0 && tie1))
                                         && (w2 > 0.0 || (w2 == 0.0 && tie2));
                        if (!inside)
                            continue;
                        const double d = (w0 * depth[0] + w1 * depth[1] + w2 * depth[2]) / area;
                        const size_t texel = card.TexelIndex(static_cast<uint32_t>(x), static_cast<uint32_t>(y));
                        // Strictly nearer wins, so on equal depth the first triangle keeps the texel.
                        if (static_cast<float>(d) < card.depth[texel]) {
                            if (card.triangle[texel] == MeshCard::INVALID)
                                ++card.coveredTexels;
                            card.depth[texel] = static_cast<float>(d);
                            card.triangle[texel] = static_cast<uint32_t>(tri);
                        }
                    }
                }
            }
        }

        // Shelf packing: tallest cards first, rows left to right. Every rectangle keeps `padding`
        // empty texels to its right and below, and the page keeps `padding` along its top/left.
        bool PackCards(std::vector<MeshCard>& cards, const MeshCardSettings& settings,
                       uint32_t& outWidth, uint32_t& outHeight, std::string* outError)
        {
            outWidth = 0;
            outHeight = 0;
            if (cards.empty())
                return true;

            const uint64_t pad = settings.padding;
            uint64_t area = 0;
            uint64_t widest = 0;
            for (const MeshCard& card : cards) {
                area += (card.width + pad) * (card.height + pad);
                widest = std::max<uint64_t>(widest, card.width + 2 * pad);
            }
            uint64_t pageWidth = 16;
            while (pageWidth * pageWidth < area || pageWidth < widest)
                pageWidth *= 2;
            if (pageWidth > settings.maxPageSize) {
                std::ostringstream text;
                text << "atlas page would be " << pageWidth << " wide (max " << settings.maxPageSize << ")";
                SetError(outError, text.str());
                return false;
            }

            std::vector<size_t> order(cards.size());
            for (size_t i = 0; i < order.size(); ++i)
                order[i] = i;
            std::stable_sort(order.begin(), order.end(), [&cards](size_t a, size_t b) {
                if (cards[a].height != cards[b].height)
                    return cards[a].height > cards[b].height;
                return cards[a].width > cards[b].width;
            });

            uint64_t x = pad;
            uint64_t y = pad;
            uint64_t rowHeight = 0;
            for (size_t index : order) {
                MeshCard& card = cards[index];
                if (x + card.width + pad > pageWidth) {
                    y += rowHeight + pad;
                    x = pad;
                    rowHeight = 0;
                }
                card.atlasX = static_cast<uint32_t>(x);
                card.atlasY = static_cast<uint32_t>(y);
                x += card.width + pad;
                rowHeight = std::max<uint64_t>(rowHeight, card.height);
            }
            const uint64_t pageHeight = y + rowHeight + pad;
            if (pageHeight > 0xFFFFFFFFull) {
                SetError(outError, "atlas page height overflow");
                return false;
            }
            outWidth = static_cast<uint32_t>(pageWidth);
            outHeight = static_cast<uint32_t>(pageHeight);
            return true;
        }

        // Share of each triangle's world area that a card sees, by n(n+1)/2 barycentric samples
        // (centroids of the upright sub-triangles of an n x n split).
        void MeasureCoverage(const std::vector<MeshCardInput>& inputs, const MeshCardSettings& settings,
                             const std::vector<std::vector<size_t>>& cardsPerInput, MeshCardBuild& build)
        {
            const uint32_t n = std::max(1u, settings.coverageSubdivision);
            std::vector<double> bary;
            for (uint32_t i = 0; i < n; ++i) {
                for (uint32_t j = 0; i + j < n; ++j) {
                    const double b1 = (i + 1.0 / 3.0) / n;
                    const double b2 = (j + 1.0 / 3.0) / n;
                    bary.push_back(1.0 - b1 - b2);
                    bary.push_back(b1);
                    bary.push_back(b2);
                }
            }
            const size_t sampleCount = bary.size() / 3;

            build.inputCoverage.assign(inputs.size(), 1.0);
            for (size_t inputIndex = 0; inputIndex < inputs.size(); ++inputIndex) {
                const MeshCardInput& input = inputs[inputIndex];
                const Mesh& mesh = *input.mesh;
                double inputArea = 0.0;
                double inputCovered = 0.0;
                for (size_t tri = 0; tri + 2 < mesh.indices.size(); tri += 3) {
                    const float* local[3];
                    double world[3][3];
                    for (int k = 0; k < 3; ++k) {
                        local[k] = mesh.vertices[mesh.indices[tri + k]].position;
                        TransformPoint(input.objectToWorld, local[k], world[k]);
                    }
                    const double area = TriangleArea(world[0], world[1], world[2]);
                    if (!(area > 0.0)) {
                        ++build.degenerateTriangles;
                        continue;
                    }
                    inputArea += area;

                    uint32_t seen = 0;
                    for (size_t s = 0; s < sampleCount; ++s) {
                        float p[3];
                        for (int c = 0; c < 3; ++c)
                            p[c] = static_cast<float>(bary[s * 3] * local[0][c] + bary[s * 3 + 1] * local[1][c] + bary[s * 3 + 2] * local[2][c]);
                        for (size_t cardIndex : cardsPerInput[inputIndex]) {
                            const MeshCard& card = build.cards[cardIndex];
                            double u, v, depth;
                            ToCard(card, p, u, v, depth);
                            const uint32_t x = static_cast<uint32_t>(std::clamp(std::floor(u), 0.0, card.width - 1.0));
                            const uint32_t y = static_cast<uint32_t>(std::clamp(std::floor(v), 0.0, card.height - 1.0));
                            const size_t texel = card.TexelIndex(x, y);
                            if (card.triangle[texel] == MeshCard::INVALID)
                                continue;
                            const double texelSize = std::max(
                                (static_cast<double>(card.localMax[card.UAxis()]) - card.localMin[card.UAxis()]) / card.width,
                                (static_cast<double>(card.localMax[card.VAxis()]) - card.localMin[card.VAxis()]) / card.height);
                            if (std::abs(depth - card.depth[texel]) <= settings.depthToleranceTexels * texelSize) {
                                ++seen;
                                break;
                            }
                        }
                    }
                    inputCovered += area * seen / sampleCount;
                }
                build.surfaceArea += inputArea;
                build.coveredArea += inputCovered;
                if (inputArea > 0.0)
                    build.inputCoverage[inputIndex] = inputCovered / inputArea;
            }
        }
    }

    void MeshCard::TexelLocalPosition(uint32_t x, uint32_t y, float out[3]) const
    {
        const uint32_t a = Axis();
        const uint32_t u = UAxis();
        const uint32_t v = VAxis();
        out[u] = localMin[u] + (localMax[u] - localMin[u]) * ((x + 0.5f) / width);
        out[v] = localMin[v] + (localMax[v] - localMin[v]) * ((y + 0.5f) / height);
        const float d = depth[TexelIndex(x, y)];
        out[a] = Positive() ? localMax[a] - d : localMin[a] + d;
    }

    bool BuildMeshCards(const std::vector<MeshCardInput>& inputs,
                        const MeshCardSettings& settings,
                        MeshCardBuild& outBuild,
                        std::string* outError)
    {
        outBuild = {};
        if (!(settings.texelsPerUnit > 0.0f) || settings.minResolution == 0 || settings.maxResolution < settings.minResolution) {
            SetError(outError, "invalid settings (texelsPerUnit > 0, 1 <= min <= max)");
            return false;
        }

        std::vector<std::vector<size_t>> cardsPerInput(inputs.size());
        for (size_t inputIndex = 0; inputIndex < inputs.size(); ++inputIndex) {
            const MeshCardInput& input = inputs[inputIndex];
            if (!input.mesh || input.mesh->indices.empty() || input.mesh->indices.size() % 3 != 0) {
                std::ostringstream text;
                text << "input " << inputIndex << " is not an indexed triangle list";
                SetError(outError, text.str());
                return false;
            }
            const Mesh& mesh = *input.mesh;
            for (uint32_t index : mesh.indices) {
                if (index >= mesh.vertices.size()) {
                    std::ostringstream text;
                    text << "input " << inputIndex << " index " << index << " >= " << mesh.vertices.size() << " vertices";
                    SetError(outError, text.str());
                    return false;
                }
            }

            // Box of the referenced vertices only.
            float lo[3] = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
            float hi[3] = { -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max(), -std::numeric_limits<float>::max() };
            for (uint32_t index : mesh.indices) {
                const float* p = mesh.vertices[index].position;
                for (int c = 0; c < 3; ++c) {
                    lo[c] = std::min(lo[c], p[c]);
                    hi[c] = std::max(hi[c], p[c]);
                }
            }

            // World length of one local unit along each local axis = length of that matrix row.
            double axisScale[3];
            for (int r = 0; r < 3; ++r) {
                const float* row = &input.objectToWorld[r * 4];
                axisScale[r] = std::sqrt(static_cast<double>(row[0]) * row[0] + static_cast<double>(row[1]) * row[1]
                                         + static_cast<double>(row[2]) * row[2]);
            }

            for (uint32_t face = 0; face < 6; ++face) {
                MeshCard card;
                card.input = static_cast<uint32_t>(inputIndex);
                card.face = face;
                for (int c = 0; c < 3; ++c) {
                    card.localMin[c] = lo[c];
                    card.localMax[c] = hi[c];
                }
                const uint32_t u = card.UAxis();
                const uint32_t v = card.VAxis();
                const double worldU = (static_cast<double>(hi[u]) - lo[u]) * axisScale[u];
                const double worldV = (static_cast<double>(hi[v]) - lo[v]) * axisScale[v];
                if (!(hi[u] > lo[u]) || !(hi[v] > lo[v]) || !(worldU > 0.0) || !(worldV > 0.0)) {
                    ++outBuild.droppedFlatCards;
                    continue;
                }
                auto resolution = [&settings](double worldExtent) {
                    const double texels = std::ceil(worldExtent * settings.texelsPerUnit - 1e-6);
                    return static_cast<uint32_t>(std::clamp(texels, static_cast<double>(settings.minResolution),
                                                            static_cast<double>(settings.maxResolution)));
                };
                card.width = resolution(worldU);
                card.height = resolution(worldV);
                CaptureCard(mesh, card);
                if (card.coveredTexels == 0) {
                    ++outBuild.droppedEmptyCards;
                    continue;
                }
                cardsPerInput[inputIndex].push_back(outBuild.cards.size());
                outBuild.cardTexels += static_cast<uint64_t>(card.width) * card.height;
                outBuild.coveredTexels += card.coveredTexels;
                outBuild.cards.push_back(std::move(card));
            }
        }

        if (!PackCards(outBuild.cards, settings, outBuild.pageWidth, outBuild.pageHeight, outError))
            return false;
        MeasureCoverage(inputs, settings, cardsPerInput, outBuild);
        return true;
    }

    uint64_t CountAtlasOverlapTexels(const MeshCardBuild& build, uint32_t padding)
    {
        const uint64_t width = build.pageWidth;
        const uint64_t height = build.pageHeight;
        if (width * height > (1ull << 30))
            return UINT64_MAX;
        std::vector<uint8_t> claimed(static_cast<size_t>(width * height), 0);
        uint64_t overlap = 0;
        for (const MeshCard& card : build.cards) {
            const uint64_t x1 = static_cast<uint64_t>(card.atlasX) + card.width + padding;
            const uint64_t y1 = static_cast<uint64_t>(card.atlasY) + card.height + padding;
            if (card.atlasX < padding || card.atlasY < padding || x1 > width || y1 > height)
                return UINT64_MAX - 1; // outside the page (or its border padding)
            for (uint64_t y = card.atlasY; y < y1; ++y) {
                for (uint64_t x = card.atlasX; x < x1; ++x) {
                    uint8_t& c = claimed[static_cast<size_t>(y * width + x)];
                    if (c)
                        ++overlap;
                    c = 1;
                }
            }
        }
        return overlap;
    }
}
