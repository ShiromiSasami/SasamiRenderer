#include "Renderer/VirtualShadow/GpuVirtualShadowSelfTest.h"

#include "Renderer/VirtualShadow/GpuVirtualShadowPageBuilder.h"
#include "Renderer/VirtualShadow/GpuVirtualShadowRasterizer.h"
#include "Renderer/VirtualShadow/VirtualShadowClipmap.h"
#include "Renderer/VirtualShadow/VirtualShadowPageMarker.h"
#include "Renderer/VirtualShadow/VirtualShadowPageTable.h"
#include "Renderer/VirtualShadow/VirtualShadowSyntheticView.h"
import Sasami.Common;

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <vector>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    namespace
    {
        struct CaseResult
        {
            bool ok = false;
            std::string text;
        };

        CaseResult RunCase(GpuVirtualShadowPageBuilder& builder, const SyntheticGroundView& view,
                           const float lightForward[3], uint32_t poolPagesPerAxis, const char* name)
        {
            CaseResult result;
            VirtualShadowSettings settings{};
            settings.poolPagesPerAxis = poolPagesPerAxis;
            VirtualShadowClipmap clipmap;
            clipmap.Build(settings, lightForward, view.cameraPos, view.pixelAngle);

            PageMarkingInput input{};
            input.depth = view.depth.data();
            input.width = view.width;
            input.height = view.height;
            input.invViewProjection = view.invViewProjection;
            input.cameraPos = view.cameraPos;

            const auto cpuStart = Common::Performance::ScopedPerfTimer::Now();
            VirtualShadowPageTable cpu;
            cpu.Reset(settings.LevelCount(), settings.PoolPageCount());
            const PageMarkingStats cpuStats = MarkVisiblePages(input, clipmap, cpu);
            cpu.Allocate();
            const double cpuMs = Common::Performance::MillisecondsSince(cpuStart);

            const auto gpuStart = Common::Performance::ScopedPerfTimer::Now();
            GpuPageBuildResult gpu;
            std::string error;
            if (!builder.BuildAndReadback(input, clipmap, gpu, error)) {
                result.text = std::string(name) + ":ERR " + error;
                return result;
            }
            const double gpuMs = Common::Performance::MillisecondsSince(gpuStart);

            // The allocator is integer logic: the CPU allocation of the GPU's own flags must equal
            // the GPU table exactly, whatever the marking did.
            VirtualShadowPageTable fromGpuFlags;
            fromGpuFlags.Reset(settings.LevelCount(), settings.PoolPageCount());
            uint32_t flagMismatch = 0;
            uint32_t tableMismatch = 0;
            uint32_t allocMismatch = 0;
            const int levelCount = settings.LevelCount();
            for (int l = 0; l < levelCount; ++l) {
                for (uint32_t p = 0; p < PAGES_PER_LEVEL; ++p) {
                    const size_t i = static_cast<size_t>(l) * PAGES_PER_LEVEL + p;
                    const uint32_t px = p % PAGES_PER_AXIS;
                    const uint32_t py = p / PAGES_PER_AXIS;
                    flagMismatch += (gpu.flags[i] != 0) != cpu.IsRequested(l, px, py) ? 1u : 0u;
                    if (gpu.flags[i] != 0) {
                        fromGpuFlags.Request(l, px, py);
                    }
                }
            }
            fromGpuFlags.Allocate();
            for (int l = 0; l < levelCount; ++l) {
                for (uint32_t p = 0; p < PAGES_PER_LEVEL; ++p) {
                    const size_t i = static_cast<size_t>(l) * PAGES_PER_LEVEL + p;
                    const uint32_t px = p % PAGES_PER_AXIS;
                    const uint32_t py = p / PAGES_PER_AXIS;
                    tableMismatch += gpu.pageTable[i] != cpu.Lookup(l, px, py) ? 1u : 0u;
                    allocMismatch += gpu.pageTable[i] != fromGpuFlags.Lookup(l, px, py) ? 1u : 0u;
                }
            }
            const bool countsOk = gpu.requested == fromGpuFlags.RequestedCount() && gpu.mapped == fromGpuFlags.MappedCount()
                                  && gpu.geometryPixels == cpuStats.geometryPixels;
            result.ok = flagMismatch == 0 && tableMismatch == 0 && allocMismatch == 0 && countsOk
                        && gpu.outOfRangePixels == cpuStats.outOfRangePixels;

            std::ostringstream out;
            out << std::fixed << std::setprecision(2);
            out << name << ":pool=" << settings.PoolPageCount() << " requested=" << cpu.RequestedCount() << "/" << gpu.requested
                << " mapped=" << cpu.MappedCount() << "/" << gpu.mapped << " pixels=" << cpuStats.geometryPixels << "/"
                << gpu.geometryPixels << " outOfRange=" << cpuStats.outOfRangePixels << "/" << gpu.outOfRangePixels
                << " flagMismatch=" << flagMismatch << " tableMismatch=" << tableMismatch << " allocMismatch=" << allocMismatch
                << " cpuMs=" << cpuMs << " gpuMs=" << gpuMs;
            result.text = out.str();
            return result;
        }

        // Ground quad (y = 0, +-2000 m, so its edges fall inside the coarse levels' mapped pages) and
        // boxes from 1 m to 80 m, lifted 0.25 m so no face is coplanar with the ground.
        std::vector<float> BuildSyntheticCasters()
        {
            std::vector<float> tris;
            auto push = [&tris](const float* p) { tris.insert(tris.end(), p, p + 3); };
            const float g = 2000.0f;
            const float ground[4][3] = { { -g, 0.0f, -g }, { g, 0.0f, -g }, { g, 0.0f, g }, { -g, 0.0f, g } };
            for (const int i : { 0, 1, 2, 0, 2, 3 }) {
                push(ground[i]);
            }
            const float boxes[][6] = {
                { 3.0f, 1.25f, 10.0f, 1.0f, 1.0f, 1.0f },
                { -8.0f, 3.25f, 40.0f, 2.0f, 3.0f, 2.0f },
                { 0.0f, 6.0f, 25.0f, 4.0f, 0.2f, 4.0f },
                { 30.0f, 10.25f, 200.0f, 8.0f, 10.0f, 8.0f },
                { -150.0f, 40.25f, 900.0f, 40.0f, 40.0f, 40.0f },
            };
            // Corner c has bit 0 = +x, bit 1 = +y, bit 2 = +z; two triangles per face.
            const int faces[6][4] = { { 0, 1, 3, 2 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 3, 7, 6 }, { 0, 2, 6, 4 }, { 1, 3, 7, 5 } };
            for (const auto& b : boxes) {
                float corners[8][3];
                for (int c = 0; c < 8; ++c) {
                    corners[c][0] = b[0] + ((c & 1) ? b[3] : -b[3]);
                    corners[c][1] = b[1] + ((c & 2) ? b[4] : -b[4]);
                    corners[c][2] = b[2] + ((c & 4) ? b[5] : -b[5]);
                }
                for (const auto& f : faces) {
                    for (const int i : { 0, 1, 2, 0, 2, 3 }) {
                        push(corners[f[i]]);
                    }
                }
            }
            return tris;
        }

        // CPU rasteriser over the mapped pages: per pool texel the nearest (largest, clamped) depth of
        // the triangles covering its centre, the depth tolerance of those triangles, and whether the
        // centre lies within a triangle's edge tolerance (then the texel is not compared).
        struct RasterReference
        {
            std::vector<float> depth;        // mappedPages * PAGE_SIZE^2, indexed by physical page
            std::vector<float> tolerance;
            std::vector<uint8_t> ambiguous;
        };

        void RasterizeReference(const VirtualShadowClipmap& clipmap, const VirtualShadowPageTable& table,
                                const std::vector<float>& tris, RasterReference& ref)
        {
            constexpr uint32_t pageTexels = PAGE_SIZE * PAGE_SIZE;
            const size_t texels = static_cast<size_t>(table.MappedCount()) * pageTexels;
            ref.depth.assign(texels, 0.0f);
            ref.tolerance.assign(texels, 0.0f);
            ref.ambiguous.assign(texels, 0);
            const float* right = clipmap.LightRight();
            const float* up = clipmap.LightUp();
            const float* forward = clipmap.LightForward();
            const float halfInvDepthRange = clipmap.HalfInvDepthRange();
            const double half = static_cast<double>(VIRTUAL_SIZE) * 0.5;
            const std::vector<ClipmapLevel>& levels = clipmap.Levels();
            for (size_t l = 0; l < levels.size(); ++l) {
                const ClipmapLevel& level = levels[l];
                for (size_t t = 0; t + 9 <= tris.size(); t += 9) {
                    double vx[3];
                    double vy[3];
                    double vz[3];
                    double maxNdc = 0.0;
                    for (int k = 0; k < 3; ++k) {
                        const float* p = &tris[t + static_cast<size_t>(k) * 3];
                        // Same float ops as VSMain.
                        const float rel[3] = { p[0] - level.center[0], p[1] - level.center[1], p[2] - level.center[2] };
                        const float u = (rel[0] * right[0] + rel[1] * right[1] + rel[2] * right[2]) * level.halfInvRadius + 0.5f;
                        const float v = 0.5f - (rel[0] * up[0] + rel[1] * up[1] + rel[2] * up[2]) * level.halfInvRadius;
                        vx[k] = static_cast<double>(u) * VIRTUAL_SIZE;
                        vy[k] = static_cast<double>(v) * VIRTUAL_SIZE;
                        vz[k] = 0.5f - (rel[0] * forward[0] + rel[1] * forward[1] + rel[2] * forward[2]) * halfInvDepthRange;
                        maxNdc = (std::max)({ maxNdc, std::fabs(vx[k] / half - 1.0), std::fabs(vy[k] / half - 1.0) });
                    }
                    const double area = (vx[1] - vx[0]) * (vy[2] - vy[0]) - (vy[1] - vy[0]) * (vx[2] - vx[0]);
                    if (std::fabs(area) < 1e-6) {
                        continue;
                    }
                    // 16.8 fixed-point snapping, plus the float error of clipping a vertex maxNdc
                    // viewports away (the hardware clips what leaves its guard band).
                    const double edgeTol = 1.0 / 32.0 + maxNdc * 8.0 * 1.1920929e-7 * half;
                    const double len[3] = {
                        std::hypot(vx[2] - vx[1], vy[2] - vy[1]),
                        std::hypot(vx[0] - vx[2], vy[0] - vy[2]),
                        std::hypot(vx[1] - vx[0], vy[1] - vy[0]),
                    };
                    const double dzdx = ((vz[1] - vz[0]) * (vy[2] - vy[0]) - (vz[2] - vz[0]) * (vy[1] - vy[0])) / area;
                    const double dzdy = ((vz[2] - vz[0]) * (vx[1] - vx[0]) - (vz[1] - vz[0]) * (vx[2] - vx[0])) / area;
                    const float depthTol = static_cast<float>(4e-6 + (std::fabs(dzdx) + std::fabs(dzdy)) * edgeTol);

                    const double maxCoord = static_cast<double>(VIRTUAL_SIZE - 1);
                    const auto lo = [&](const double* c) {
                        return static_cast<uint32_t>(std::clamp(std::floor((std::min)({ c[0], c[1], c[2] }) - edgeTol), 0.0, maxCoord));
                    };
                    const auto hi = [&](const double* c) {
                        return static_cast<uint32_t>(std::clamp(std::ceil((std::max)({ c[0], c[1], c[2] }) + edgeTol), 0.0, maxCoord));
                    };
                    if ((std::max)({ vx[0], vx[1], vx[2] }) + edgeTol < 0.0 || (std::min)({ vx[0], vx[1], vx[2] }) - edgeTol > maxCoord + 1.0 ||
                        (std::max)({ vy[0], vy[1], vy[2] }) + edgeTol < 0.0 || (std::min)({ vy[0], vy[1], vy[2] }) - edgeTol > maxCoord + 1.0) {
                        continue;
                    }
                    const uint32_t x0 = lo(vx);
                    const uint32_t x1 = hi(vx);
                    const uint32_t y0 = lo(vy);
                    const uint32_t y1 = hi(vy);
                    for (uint32_t py = y0 / PAGE_SIZE; py <= y1 / PAGE_SIZE; ++py) {
                        for (uint32_t px = x0 / PAGE_SIZE; px <= x1 / PAGE_SIZE; ++px) {
                            const uint32_t physical = table.Lookup(static_cast<int>(l), px, py);
                            if (physical == UNMAPPED_PAGE) {
                                continue;
                            }
                            const uint32_t tx0 = (std::max)(x0, px * PAGE_SIZE);
                            const uint32_t tx1 = (std::min)(x1, px * PAGE_SIZE + PAGE_SIZE - 1);
                            const uint32_t ty0 = (std::max)(y0, py * PAGE_SIZE);
                            const uint32_t ty1 = (std::min)(y1, py * PAGE_SIZE + PAGE_SIZE - 1);
                            for (uint32_t ty = ty0; ty <= ty1; ++ty) {
                                for (uint32_t tx = tx0; tx <= tx1; ++tx) {
                                    const double sx = tx + 0.5;
                                    const double sy = ty + 0.5;
                                    double b[3];
                                    double minDistance = 1e30;
                                    for (int k = 0; k < 3; ++k) {
                                        const int a = (k + 1) % 3;
                                        const int c = (k + 2) % 3;
                                        const double w = (vx[c] - vx[a]) * (sy - vy[a]) - (vy[c] - vy[a]) * (sx - vx[a]);
                                        b[k] = w / area;
                                        minDistance = (std::min)(minDistance, b[k] * std::fabs(area) / len[k]);
                                    }
                                    if (minDistance < -edgeTol) {
                                        continue;
                                    }
                                    const size_t i = static_cast<size_t>(physical) * pageTexels
                                                     + (ty % PAGE_SIZE) * PAGE_SIZE + tx % PAGE_SIZE;
                                    if (minDistance < edgeTol) {
                                        ref.ambiguous[i] = 1;
                                        continue;
                                    }
                                    const float z = static_cast<float>(std::clamp(b[0] * vz[0] + b[1] * vz[1] + b[2] * vz[2], 0.0, 1.0));
                                    ref.depth[i] = (std::max)(ref.depth[i], z);
                                    ref.tolerance[i] = (std::max)(ref.tolerance[i], depthTol);
                                }
                            }
                        }
                    }
                }
            }
        }

        CaseResult RunRasterCase(GpuVirtualShadowRasterizer& rasterizer, const SyntheticGroundView& view,
                                 const std::vector<float>& casters, const float lightForward[3],
                                 uint32_t poolPagesPerAxis, const char* name)
        {
            CaseResult result;
            VirtualShadowSettings settings{};
            settings.poolPagesPerAxis = poolPagesPerAxis;
            VirtualShadowClipmap clipmap;
            clipmap.Build(settings, lightForward, view.cameraPos, view.pixelAngle);
            PageMarkingInput input{};
            input.depth = view.depth.data();
            input.width = view.width;
            input.height = view.height;
            input.invViewProjection = view.invViewProjection;
            input.cameraPos = view.cameraPos;
            // The page table comes from the CPU reference, which `render.vsm gpu` shows the GPU
            // builder reproduces exactly.
            VirtualShadowPageTable table;
            table.Reset(settings.LevelCount(), settings.PoolPageCount());
            MarkVisiblePages(input, clipmap, table);
            table.Allocate();
            std::vector<uint32_t> pageTable(static_cast<size_t>(settings.LevelCount()) * PAGES_PER_LEVEL);
            for (int l = 0; l < settings.LevelCount(); ++l) {
                for (uint32_t p = 0; p < PAGES_PER_LEVEL; ++p) {
                    pageTable[static_cast<size_t>(l) * PAGES_PER_LEVEL + p] = table.Lookup(l, p % PAGES_PER_AXIS, p / PAGES_PER_AXIS);
                }
            }

            const auto gpuStart = Common::Performance::ScopedPerfTimer::Now();
            std::vector<uint32_t> pool;
            std::string error;
            if (!rasterizer.RasterizeAndReadback(clipmap, casters, pageTable, pool, error)) {
                result.text = std::string(name) + ":ERR " + error;
                return result;
            }
            const double gpuMs = Common::Performance::MillisecondsSince(gpuStart);

            const auto cpuStart = Common::Performance::ScopedPerfTimer::Now();
            RasterReference ref;
            RasterizeReference(clipmap, table, casters, ref);
            const double cpuMs = Common::Performance::MillisecondsSince(cpuStart);

            uint64_t compared = 0;
            uint64_t covered = 0;
            uint64_t skipped = 0;
            uint64_t coverageMismatch = 0;
            uint64_t depthMismatch = 0;
            uint64_t strayWrites = 0;
            float maxDepthError = 0.0f;
            const uint32_t poolSize = poolPagesPerAxis * PAGE_SIZE;
            for (uint32_t physical = 0; physical < settings.PoolPageCount(); ++physical) {
                const uint32_t baseX = (physical % poolPagesPerAxis) * PAGE_SIZE;
                const uint32_t baseY = (physical / poolPagesPerAxis) * PAGE_SIZE;
                for (uint32_t ly = 0; ly < PAGE_SIZE; ++ly) {
                    for (uint32_t lx = 0; lx < PAGE_SIZE; ++lx) {
                        const uint32_t bits = pool[static_cast<size_t>(baseY + ly) * poolSize + baseX + lx];
                        if (physical >= table.MappedCount()) {
                            strayWrites += bits != 0 ? 1u : 0u;
                            continue;
                        }
                        const size_t i = static_cast<size_t>(physical) * PAGE_SIZE * PAGE_SIZE + ly * PAGE_SIZE + lx;
                        if (ref.ambiguous[i] != 0) {
                            ++skipped;
                            continue;
                        }
                        ++compared;
                        float gpuDepth = 0.0f;
                        std::memcpy(&gpuDepth, &bits, sizeof(gpuDepth));
                        const float refDepth = ref.depth[i];
                        covered += refDepth > 0.0f ? 1u : 0u;
                        const float error = std::fabs(gpuDepth - refDepth);
                        // Written as "not within" so a NaN read back counts as a mismatch.
                        if (error <= ref.tolerance[i]) {
                            maxDepthError = (std::max)(maxDepthError, error);
                        } else if ((gpuDepth > 0.0f) != (refDepth > 0.0f)) {
                            ++coverageMismatch;
                        } else {
                            ++depthMismatch;
                        }
                    }
                }
            }
            result.ok = coverageMismatch == 0 && depthMismatch == 0 && strayWrites == 0 && covered > 0;

            std::ostringstream out;
            out << std::fixed << std::setprecision(2);
            out << name << ":pool=" << settings.PoolPageCount() << " requested=" << table.RequestedCount()
                << " mapped=" << table.MappedCount() << " triangles=" << casters.size() / 9 << " compared=" << compared
                << " covered=" << covered << " skippedNearEdge=" << skipped << " coverageMismatch=" << coverageMismatch
                << " depthMismatch=" << depthMismatch << " strayWrites=" << strayWrites << std::scientific
                << std::setprecision(1) << " maxDepthError=" << maxDepthError << std::fixed << std::setprecision(2)
                << " cpuMs=" << cpuMs << " gpuMs=" << gpuMs;
            result.text = out.str();
            return result;
        }
    }

    std::string RunGpuVirtualShadowCheck(GpuVirtualShadowPageBuilder& builder, uint32_t width, uint32_t height)
    {
        const SyntheticGroundView view(width, height);
        const float slanted[3] = { 0.4f, -0.8f, 0.3f };
        const float grazing[3] = { -0.9f, -0.15f, 0.4f };
        const CaseResult cases[] = {
            RunCase(builder, view, slanted, 64, "slanted"),
            RunCase(builder, view, grazing, 64, "grazing"),
            RunCase(builder, view, slanted, 8, "overflow"),
        };
        bool ok = true;
        std::ostringstream out;
        for (const CaseResult& c : cases) {
            ok &= c.ok;
        }
        out << (ok ? "OK" : "ERR mismatch") << " size=" << width << "x" << height;
        for (const CaseResult& c : cases) {
            out << " | " << c.text;
        }
        return out.str();
    }

    std::string RunGpuVirtualShadowRasterCheck(GpuVirtualShadowRasterizer& rasterizer, uint32_t width, uint32_t height)
    {
        const SyntheticGroundView view(width, height);
        const std::vector<float> casters = BuildSyntheticCasters();
        const float slanted[3] = { 0.4f, -0.8f, 0.3f };
        const float grazing[3] = { -0.9f, -0.15f, 0.4f };
        const CaseResult cases[] = {
            RunRasterCase(rasterizer, view, casters, slanted, 32, "slanted"),
            RunRasterCase(rasterizer, view, casters, grazing, 32, "grazing"),
            RunRasterCase(rasterizer, view, casters, slanted, 8, "overflow"),
        };
        bool ok = true;
        for (const CaseResult& c : cases) {
            ok &= c.ok;
        }
        std::ostringstream out;
        out << (ok ? "OK" : "ERR mismatch") << " size=" << width << "x" << height;
        for (const CaseResult& c : cases) {
            out << " | " << c.text;
        }
        return out.str();
    }
}
