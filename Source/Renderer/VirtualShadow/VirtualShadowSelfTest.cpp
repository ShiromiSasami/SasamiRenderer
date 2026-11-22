#include "Renderer/VirtualShadow/VirtualShadowSelfTest.h"

#include "Renderer/VirtualShadow/VirtualShadowClipmap.h"
#include "Renderer/VirtualShadow/VirtualShadowPageMarker.h"
#include "Renderer/VirtualShadow/VirtualShadowPageTable.h"
#include "Renderer/VirtualShadow/VirtualShadowSyntheticView.h"

#include "Foundation/Math/MathUtil.h"
#include "Foundation/Math/ViewProjection.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <sstream>
#include <vector>

namespace SasamiEngine::Render::VirtualShadow
{
    namespace
    {
        struct Checker
        {
            int checks = 0;
            std::ostringstream failures;
            bool failed = false;

            void Expect(bool ok, const char* what)
            {
                ++checks;
                if (!ok && !failed) {
                    failures << what;
                    failed = true;
                }
            }
        };

        uint32_t NextRandom(uint32_t& state)
        {
            state = state * 1664525u + 1013904223u;
            return state >> 8;
        }
        float RandomUnit(uint32_t& state) { return static_cast<float>(NextRandom(state)) / 16777216.0f; }
    }

    std::string RunVirtualShadowSelfTest()
    {
        Checker check;
        const VirtualShadowSettings settings{};
        const float lightForward[3] = { 0.4f, -0.8f, 0.3f };
        const SyntheticGroundView view(320, 180);

        VirtualShadowClipmap clipmap;
        clipmap.Build(settings, lightForward, view.cameraPos, view.pixelAngle);
        const std::vector<ClipmapLevel>& levels = clipmap.Levels();
        check.Expect(static_cast<int>(levels.size()) == settings.LevelCount(), "level count");

        // 1-2. Level selection: the point lies inside the level, and the texel is no finer than a
        // pixel and (unless clamped to the first level or forced up by containment) under 2 pixels.
        bool containOk = true;
        bool footprintOk = true;
        bool rangeOk = true;
        for (float d = 0.01f; d < 30000.0f; d *= 1.17f) {
            const int index = clipmap.SelectLevel(d);
            if (index < 0) {
                // Only out of range once even the last level's texel is finer than a pixel.
                rangeOk &= levels.back().texelWorldSize < d * view.pixelAngle;
                continue;
            }
            const ClipmapLevel& level = levels[static_cast<size_t>(index)];
            containOk &= level.radius >= d;
            const float pixel = d * view.pixelAngle;
            const bool clampedLow = index == 0;
            footprintOk &= clampedLow || level.texelWorldSize >= pixel * 0.999f;
            footprintOk &= clampedLow || level.texelWorldSize < pixel * 2.001f;
        }
        check.Expect(containOk, "selected level does not contain the point");
        check.Expect(footprintOk, "texel footprint not within [1, 2) pixels");
        check.Expect(rangeOk, "out of range below the last level");

        // 3-4. Snapping: the camera lands within half a page of each level's centre, and the
        // centre is a whole number of pages in light space.
        bool centreOk = true;
        bool snapOk = true;
        for (size_t i = 0; i < levels.size(); ++i) {
            const VirtualTexel t = clipmap.Project(static_cast<int>(i), view.cameraPos);
            const float half = VIRTUAL_SIZE * 0.5f;
            centreOk &= t.valid && std::fabs(t.x - half) <= PAGE_SIZE * 0.5f + 0.01f && std::fabs(t.y - half) <= PAGE_SIZE * 0.5f + 0.01f;
            const float r = Foundation::Math::Dot3(levels[i].center, clipmap.LightRight()) / levels[i].pageWorldSize;
            const float u = Foundation::Math::Dot3(levels[i].center, clipmap.LightUp()) / levels[i].pageWorldSize;
            snapOk &= std::fabs(r - std::round(r)) < 1e-3f && std::fabs(u - std::round(u)) < 1e-3f;
        }
        check.Expect(centreOk, "camera not at the level centre");
        check.Expect(snapOk, "level centre not snapped to pages");

        // 5-6. Points inside the level project inside it; texel centres round-trip through the inverse.
        uint32_t rng = 12345u;
        bool insideOk = true;
        float worstRoundTrip = 0.0f;
        float worstMatrix = 0.0f;
        for (size_t i = 0; i < levels.size(); ++i) {
            const ClipmapLevel& level = levels[i];
            for (int n = 0; n < 64; ++n) {
                const float a = (RandomUnit(rng) * 2.0f - 1.0f) * level.radius * 0.98f;
                const float b = (RandomUnit(rng) * 2.0f - 1.0f) * level.radius * 0.98f;
                const float c = (RandomUnit(rng) * 2.0f - 1.0f) * settings.depthRange * 0.98f;
                float p[3] = {};
                for (int k = 0; k < 3; ++k) {
                    p[k] = level.center[k] + clipmap.LightRight()[k] * a + clipmap.LightUp()[k] * b + clipmap.LightForward()[k] * c;
                }
                insideOk &= clipmap.Project(static_cast<int>(i), p).valid;

                const float tx = std::floor(RandomUnit(rng) * VIRTUAL_SIZE) + 0.5f;
                const float ty = std::floor(RandomUnit(rng) * VIRTUAL_SIZE) + 0.5f;
                float w[3] = {};
                clipmap.Unproject(static_cast<int>(i), tx, ty, 0.5f, w);
                const VirtualTexel back = clipmap.Project(static_cast<int>(i), w);
                worstRoundTrip = (std::max)(worstRoundTrip, (std::max)(std::fabs(back.x - tx), std::fabs(back.y - ty)));
                // The raster matrix agrees with Project to within a texel on levels >= 0 (the
                // fine levels lose precision through the eye offset, see ClipmapLevel).
                if (level.level >= 0) {
                    float clip[4] = {};
                    TransformPoint(level.viewProjection, w, clip);
                    const float mx = (clip[0] * 0.5f + 0.5f) * VIRTUAL_SIZE;
                    const float my = (0.5f - clip[1] * 0.5f) * VIRTUAL_SIZE;
                    worstMatrix = (std::max)(worstMatrix, (std::max)(std::fabs(mx - tx), std::fabs(my - ty)));
                }
            }
        }
        check.Expect(insideOk, "point inside the level projected outside");
        check.Expect(worstRoundTrip < 0.25f, "texel round trip error >= 0.25 texel");
        check.Expect(worstMatrix < 1.0f, "raster matrix disagrees with Project by >= 1 texel");

        // 7. Allocation: deterministic order, unique physical pages, overflow counted.
        VirtualShadowPageTable smallTable;
        smallTable.Reset(2, 4);
        smallTable.Request(1, 5, 5);
        smallTable.Request(0, 3, 2);
        smallTable.Request(0, 1, 2);
        smallTable.Request(0, 1, 2);
        smallTable.Request(1, 0, 0);
        smallTable.Request(0, 127, 127);
        smallTable.Request(0, 128, 0);  // out of range, ignored
        smallTable.Allocate();
        check.Expect(smallTable.RequestedCount() == 5, "requested count");
        check.Expect(smallTable.MappedCount() == 4 && smallTable.OverflowCount() == 1, "mapped / overflow count");
        check.Expect(smallTable.Lookup(0, 1, 2) == 0 && smallTable.Lookup(0, 3, 2) == 1 && smallTable.Lookup(0, 127, 127) == 2 &&
                     smallTable.Lookup(1, 0, 0) == 3 && smallTable.Lookup(1, 5, 5) == UNMAPPED_PAGE, "allocation order");

        // 8. Marking the synthetic view: every geometry pixel's page is requested and mapped,
        // and a second run gives the same table.
        PageMarkingInput input{};
        input.depth = view.depth.data();
        input.width = view.width;
        input.height = view.height;
        input.invViewProjection = view.invViewProjection;
        input.cameraPos = view.cameraPos;
        VirtualShadowPageTable table;
        table.Reset(clipmap.Settings().LevelCount(), clipmap.Settings().PoolPageCount());
        const PageMarkingStats stats = MarkVisiblePages(input, clipmap, table);
        table.Allocate();
        check.Expect(stats.geometryPixels > input.width * input.height / 3, "synthetic view has too little ground");
        bool coveredOk = true;
        std::set<uint32_t> physical;
        for (uint32_t y = 0; y < input.height; ++y) {
            for (uint32_t x = 0; x < input.width; ++x) {
                const float depth = view.depth[static_cast<size_t>(y) * input.width + x];
                if (depth <= 0.0f) {
                    continue;
                }
                float world[3] = {};
                float distanceSq = 0.0f;
                if (!ReconstructMarkingPixel(input, 1.0f / input.width, 1.0f / input.height, x, y, world, distanceSq)) {
                    continue;
                }
                const int level = clipmap.SelectLevelFromSquaredDistance(distanceSq);
                const VirtualTexel t = clipmap.Project(level, world);
                if (level < 0 || !t.valid) {
                    continue;
                }
                const uint32_t page = table.Lookup(level, static_cast<uint32_t>(t.x) / PAGE_SIZE, static_cast<uint32_t>(t.y) / PAGE_SIZE);
                coveredOk &= page != UNMAPPED_PAGE;
                physical.insert(page);
            }
        }
        check.Expect(coveredOk, "a geometry pixel's page is not mapped");
        check.Expect(table.OverflowCount() == 0, "synthetic view overflowed the pool");
        VirtualShadowPageTable again;
        again.Reset(clipmap.Settings().LevelCount(), clipmap.Settings().PoolPageCount());
        MarkVisiblePages(input, clipmap, again);
        again.Allocate();
        bool sameOk = again.RequestedCount() == table.RequestedCount();
        for (int l = 0; l < table.LevelCount() && sameOk; ++l) {
            for (uint32_t p = 0; p < PAGES_PER_LEVEL && sameOk; ++p) {
                sameOk &= again.Lookup(l, p % PAGES_PER_AXIS, p / PAGES_PER_AXIS) == table.Lookup(l, p % PAGES_PER_AXIS, p / PAGES_PER_AXIS);
            }
        }
        check.Expect(sameOk, "marking is not deterministic");

        std::ostringstream out;
        out << (check.failed ? "ERR " : "OK ") << "checks=" << check.checks;
        if (check.failed) {
            out << " first=\"" << check.failures.str() << "\"";
        }
        out << " roundTrip=" << worstRoundTrip << " matrix=" << worstMatrix << " pixels=" << stats.geometryPixels
            << " outOfRange=" << stats.outOfRangePixels << " pages=" << table.RequestedCount()
            << " usedPhysical=" << physical.size() << " perLevel=";
        bool first = true;
        for (int l = 0; l < table.LevelCount(); ++l) {
            const uint32_t n = table.RequestedCount(l);
            if (n == 0) {
                continue;
            }
            out << (first ? "" : ",") << levels[static_cast<size_t>(l)].level << ":" << n;
            first = false;
        }
        return out.str();
    }

    std::string DescribeVirtualShadowLayout(const float lightForward[3], const float cameraPos[3], float pixelAngle)
    {
        VirtualShadowClipmap clipmap;
        clipmap.Build(VirtualShadowSettings{}, lightForward, cameraPos, pixelAngle);
        std::ostringstream out;
        out << "OK levels=" << clipmap.Levels().size() << " pool=" << clipmap.Settings().PoolPageCount()
            << " pixelAngle=" << pixelAngle;
        for (const ClipmapLevel& level : clipmap.Levels()) {
            out << " | L" << level.level << " r=" << level.radius << " texel=" << level.texelWorldSize;
        }
        const float distances[] = { 1.0f, 10.0f, 80.0f, 300.0f, 1000.0f };
        out << " | select";
        for (float d : distances) {
            const int index = clipmap.SelectLevel(d);
            out << " " << d << "m->" << (index < 0 ? -999 : clipmap.Levels()[static_cast<size_t>(index)].level);
        }
        return out.str();
    }
}
