#include "Application/Placement/RuleScatter.h"

#include "Application/Gameplay/TriangleBvh.h"
#include "Application/Placement/PlacementRandom.h"

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Application::Placement
{
    namespace
    {
        constexpr uint32_t kCandidatesPerPoint = 30; // Bridson's k
        constexpr uint32_t kEmptyCell = 0xFFFFFFFFu;
        constexpr float kPi = 3.14159265358979f;
        constexpr float kTwoPi = 6.28318530718f;

        void Cross(const float a[3], const float b[3], float out[3])
        {
            out[0] = a[1] * b[2] - a[2] * b[1];
            out[1] = a[2] * b[0] - a[0] * b[2];
            out[2] = a[0] * b[1] - a[1] * b[0];
        }

        float Length(const float v[3]) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }

        // MakeYawScaleTranslation with local +Y turned toward the surface normal by `align`. Rows are
        // where local +X, +Y, +Z go (row-vector convention): right = up x forward, forward = right x up,
        // which for up = +Y gives exactly the yaw-only rows.
        PlacementMatrix MakeAlignedTransform(float yaw, float scale, float align, const float normal[3],
                                             float x, float y, float z)
        {
            if (!(align > 0.0f)) {
                return MakeYawScaleTranslation(yaw, scale, x, y, z);
            }
            const float t = (std::min)(align, 1.0f);
            float up[3] = { normal[0] * t, 1.0f - t + normal[1] * t, normal[2] * t };
            const float upLength = Length(up);
            if (!(upLength > 1e-6f)) {
                return MakeYawScaleTranslation(yaw, scale, x, y, z);
            }
            for (float& c : up) c /= upLength;

            float forward0[3] = { std::sin(yaw), 0.0f, std::cos(yaw) };
            float right[3];
            Cross(up, forward0, right);
            if (Length(right) < 1e-4f) {
                // up is horizontal along the heading (a wall): head 90 degrees to the side instead.
                forward0[0] = std::cos(yaw);
                forward0[2] = -std::sin(yaw);
                Cross(up, forward0, right);
            }
            const float rightLength = Length(right);
            for (float& c : right) c /= rightLength;
            float forward[3];
            Cross(right, up, forward);

            return {
                right[0] * scale,   right[1] * scale,   right[2] * scale,   0.0f,
                up[0] * scale,      up[1] * scale,      up[2] * scale,      0.0f,
                forward[0] * scale, forward[1] * scale, forward[2] * scale, 0.0f,
                x,                  y,                  z,                  1.0f,
            };
        }
    }

    std::vector<PlacementPoint> PoissonDiskPoints(const PlacementRect& rect, float radius, uint32_t seed,
                                                  uint32_t maxPoints, bool* outGridTooLarge)
    {
        if (outGridTooLarge) {
            *outGridTooLarge = false;
        }
        std::vector<PlacementPoint> points;
        const float sizeX = rect.maxX - rect.minX;
        const float sizeZ = rect.maxZ - rect.minZ;
        if (!(radius > 0.0f) || !(sizeX > 0.0f) || !(sizeZ > 0.0f) || !std::isfinite(sizeX) || !std::isfinite(sizeZ)
            || maxPoints == 0) {
            return points;
        }

        // A cell of radius/sqrt(2) holds at most one point, so a candidate only needs the 5x5 cells around it.
        const float cell = radius / std::sqrt(2.0f);
        const double cellsX = std::ceil(static_cast<double>(sizeX) / cell);
        const double cellsZ = std::ceil(static_cast<double>(sizeZ) / cell);
        if (cellsX * cellsZ > static_cast<double>(kMaxPoissonGridCells)) {
            if (outGridTooLarge) {
                *outGridTooLarge = true;
            }
            return points;
        }
        const uint32_t gridW = (std::max)(1u, static_cast<uint32_t>(cellsX));
        const uint32_t gridH = (std::max)(1u, static_cast<uint32_t>(cellsZ));
        std::vector<uint32_t> grid(static_cast<size_t>(gridW) * gridH, kEmptyCell);
        const auto cellX = [&](float x) { return (std::min)(gridW - 1, static_cast<uint32_t>((x - rect.minX) / cell)); };
        const auto cellZ = [&](float z) { return (std::min)(gridH - 1, static_cast<uint32_t>((z - rect.minZ) / cell)); };

        std::vector<uint32_t> active;
        const auto insert = [&](PlacementPoint p) {
            const uint32_t index = static_cast<uint32_t>(points.size());
            points.push_back(p);
            active.push_back(index);
            grid[static_cast<size_t>(cellZ(p.z)) * gridW + cellX(p.x)] = index;
        };

        PlacementRandom rng(seed);
        const float firstX = rng.NextUnit();
        const float firstZ = rng.NextUnit();
        insert({ rect.minX + firstX * sizeX, rect.minZ + firstZ * sizeZ });

        const float radiusSq = radius * radius;
        while (!active.empty() && points.size() < maxPoints) {
            const size_t slot = (std::min)(active.size() - 1, static_cast<size_t>(rng.NextUnit() * static_cast<float>(active.size())));
            const PlacementPoint origin = points[active[slot]];
            bool placed = false;
            for (uint32_t k = 0; k < kCandidatesPerPoint && !placed; ++k) {
                // Uniform over the area of the annulus [radius, 2 * radius].
                const float angle = rng.NextUnit() * kTwoPi;
                const float distance = radius * std::sqrt(1.0f + 3.0f * rng.NextUnit());
                const PlacementPoint candidate{ origin.x + std::cos(angle) * distance, origin.z + std::sin(angle) * distance };
                if (candidate.x < rect.minX || candidate.x >= rect.maxX || candidate.z < rect.minZ || candidate.z >= rect.maxZ) {
                    continue;
                }
                const int cx = static_cast<int>(cellX(candidate.x));
                const int cz = static_cast<int>(cellZ(candidate.z));
                bool clear = true;
                for (int z = (std::max)(0, cz - 2); clear && z <= (std::min)(static_cast<int>(gridH) - 1, cz + 2); ++z) {
                    for (int x = (std::max)(0, cx - 2); x <= (std::min)(static_cast<int>(gridW) - 1, cx + 2); ++x) {
                        const uint32_t other = grid[static_cast<size_t>(z) * gridW + static_cast<uint32_t>(x)];
                        if (other == kEmptyCell) {
                            continue;
                        }
                        const float dx = points[other].x - candidate.x;
                        const float dz = points[other].z - candidate.z;
                        if (dx * dx + dz * dz < radiusSq) {
                            clear = false;
                            break;
                        }
                    }
                }
                if (clear) {
                    insert(candidate);
                    placed = true;
                }
            }
            if (!placed) {
                active[slot] = active.back();
                active.pop_back();
            }
        }
        return points;
    }

    std::vector<PlacementMatrix> ApplyPlacementRules(const std::vector<PlacementPoint>& points, const PlacementRect& rect,
                                                     const PlacementRules& rules, PlacementRuleStats& stats)
    {
        stats = {};
        std::vector<PlacementMatrix> transforms;
        transforms.reserve(points.size());

        const float sizeX = rect.maxX - rect.minX;
        const float sizeZ = rect.maxZ - rect.minZ;
        const bool useDensity = rules.densityRgba != nullptr && rules.densityWidth > 0 && rules.densityHeight > 0
                             && sizeX > 0.0f && sizeZ > 0.0f;
        // A little slack so slopeMax=0 still accepts flat ground whose normal is a hair off +Y.
        const float minNormalY = std::cos(std::clamp(rules.maxSlopeRadians, 0.0f, kPi)) - 1e-5f;

        PlacementRandom rng(rules.seed);
        for (const PlacementPoint& p : points) {
            ++stats.candidates;
            const float accept = rng.NextUnit();
            const float yawUnit = rng.NextUnit();
            const float scaleUnit = rng.NextUnit();

            if (useDensity) {
                const float u = std::clamp((p.x - rect.minX) / sizeX, 0.0f, 1.0f);
                const float v = std::clamp((p.z - rect.minZ) / sizeZ, 0.0f, 1.0f);
                const uint32_t px = (std::min)(rules.densityWidth - 1, static_cast<uint32_t>(u * static_cast<float>(rules.densityWidth)));
                const uint32_t py = (std::min)(rules.densityHeight - 1, static_cast<uint32_t>(v * static_cast<float>(rules.densityHeight)));
                const uint8_t density = rules.densityRgba[(static_cast<size_t>(py) * rules.densityWidth + px) * 4];
                if (accept * 255.0f >= static_cast<float>(density)) {
                    ++stats.rejectedDensity;
                    continue;
                }
            }

            SurfaceHit hit;
            hit.y = rules.fixedY;
            if (rules.surface && !rules.surface(p.x, p.z, hit)) {
                ++stats.rejectedNoSurface;
                continue;
            }
            if (hit.y < rules.heightMin || hit.y > rules.heightMax) {
                ++stats.rejectedHeight;
                continue;
            }
            if (hit.normal[1] < minNormalY) {
                ++stats.rejectedSlope;
                continue;
            }

            const float yaw = rules.randomYaw ? yawUnit * kTwoPi : 0.0f;
            const float scale = rules.scaleMin + (rules.scaleMax - rules.scaleMin) * scaleUnit;
            transforms.push_back(MakeAlignedTransform(yaw, scale, rules.alignToNormal, hit.normal, p.x, hit.y, p.z));
        }
        return transforms;
    }

    int RunPlacementSelfTest(std::string& failed)
    {
        int passed = 0;
        const auto check = [&](bool ok, const char* name) {
            if (ok) {
                ++passed;
            } else {
                failed += failed.empty() ? name : std::string(",") + name;
            }
        };
        const auto nearly = [](float a, float b, float eps) { return std::abs(a - b) <= eps; };

        // Poisson: spacing, bounds, coverage (every probe within 2r of a point), determinism, caps.
        const PlacementRect rect{ 0.0f, 0.0f, 20.0f, 20.0f };
        const float radius = 1.0f;
        const std::vector<PlacementPoint> points = PoissonDiskPoints(rect, radius, 7, 1000000);
        float minDistanceSq = 1e30f;
        bool inside = true;
        for (size_t i = 0; i < points.size(); ++i) {
            inside = inside && points[i].x >= rect.minX && points[i].x < rect.maxX && points[i].z >= rect.minZ && points[i].z < rect.maxZ;
            for (size_t j = i + 1; j < points.size(); ++j) {
                const float dx = points[i].x - points[j].x;
                const float dz = points[i].z - points[j].z;
                minDistanceSq = (std::min)(minDistanceSq, dx * dx + dz * dz);
            }
        }
        check(points.size() > 100, "poisson.count");
        check(minDistanceSq >= radius * radius * (1.0f - 1e-5f), "poisson.spacing");
        check(inside, "poisson.inside");
        bool covered = true;
        PlacementRandom probe(99);
        for (int i = 0; i < 2000 && covered; ++i) {
            const float x = rect.minX + probe.NextUnit() * 20.0f;
            const float z = rect.minZ + probe.NextUnit() * 20.0f;
            float nearestSq = 1e30f;
            for (const PlacementPoint& p : points) {
                nearestSq = (std::min)(nearestSq, (p.x - x) * (p.x - x) + (p.z - z) * (p.z - z));
            }
            covered = nearestSq <= 4.0f * radius * radius * 1.0001f;
        }
        check(covered, "poisson.coverage");

        const std::vector<PlacementPoint> again = PoissonDiskPoints(rect, radius, 7, 1000000);
        bool same = again.size() == points.size();
        for (size_t i = 0; same && i < points.size(); ++i) {
            same = again[i].x == points[i].x && again[i].z == points[i].z;
        }
        check(same, "poisson.deterministic");
        const std::vector<PlacementPoint> other = PoissonDiskPoints(rect, radius, 8, 1000000);
        check(other.size() != points.size() || other[0].x != points[0].x, "poisson.seed");
        check(PoissonDiskPoints(rect, radius, 7, 10).size() == 10, "poisson.maxPoints");
        bool tooLarge = false;
        check(PoissonDiskPoints({ 0.0f, 0.0f, 1.0e6f, 1.0e6f }, 0.01f, 1, 1000000, &tooLarge).empty() && tooLarge, "poisson.gridCap");

        // Flat ground, no rules: every point kept at fixedY.
        PlacementRules flat;
        flat.fixedY = 2.5f;
        PlacementRuleStats stats;
        const std::vector<PlacementMatrix> flatPlaced = ApplyPlacementRules(points, rect, flat, stats);
        bool flatOk = flatPlaced.size() == points.size();
        for (size_t i = 0; flatOk && i < points.size(); ++i) {
            flatOk = flatPlaced[i][12] == points[i].x && flatPlaced[i][13] == 2.5f && flatPlaced[i][14] == points[i].z;
        }
        check(flatOk, "rules.flat");

        // Density map 2x1: left half 0, right half 255.
        const uint8_t density[8] = { 0, 0, 0, 255, 255, 0, 0, 255 };
        PlacementRules masked;
        masked.densityRgba = density;
        masked.densityWidth = 2;
        masked.densityHeight = 1;
        const std::vector<PlacementMatrix> maskPlaced = ApplyPlacementRules(points, rect, masked, stats);
        uint32_t leftCount = 0;
        for (const PlacementPoint& p : points) {
            leftCount += p.x < 10.0f ? 1u : 0u;
        }
        bool maskOk = stats.rejectedDensity == leftCount && maskPlaced.size() == points.size() - leftCount;
        for (const PlacementMatrix& m : maskPlaced) {
            maskOk = maskOk && m[12] >= 10.0f;
        }
        check(maskOk, "rules.density");

        // A 30-degree ramp over x in [0, 16] (y = x tan 30), snapped to through TriangleBvh::RaycastDown.
        const float tan30 = std::tan(kPi / 6.0f);
        const float rampEnd = 16.0f;
        Gameplay::TriangleBvh bvh;
        bvh.Build({
            { { 0.0f, 0.0f, -1.0f }, { rampEnd, rampEnd * tan30, -1.0f }, { rampEnd, rampEnd * tan30, 21.0f } },
            { { 0.0f, 0.0f, -1.0f }, { rampEnd, rampEnd * tan30, 21.0f }, { 0.0f, 0.0f, 21.0f } },
        });
        PlacementRules ramp;
        ramp.surface = [&bvh](float x, float z, SurfaceHit& out) {
            Gameplay::Vec3 normal;
            if (!bvh.RaycastDown(x, z, 100.0f, -100.0f, out.y, normal)) {
                return false;
            }
            out.normal[0] = normal.x;
            out.normal[1] = normal.y;
            out.normal[2] = normal.z;
            return true;
        };
        uint32_t onRamp = 0;
        uint32_t onRampHigh = 0;
        for (const PlacementPoint& p : points) {
            onRamp += p.x <= rampEnd ? 1u : 0u;
            onRampHigh += (p.x <= rampEnd && p.x * tan30 >= 5.0f) ? 1u : 0u;
        }

        ramp.maxSlopeRadians = 20.0f * kPi / 180.0f;
        const std::vector<PlacementMatrix> steep = ApplyPlacementRules(points, rect, ramp, stats);
        check(steep.empty() && stats.rejectedSlope == onRamp && stats.rejectedNoSurface == points.size() - onRamp, "rules.slopeReject");

        ramp.maxSlopeRadians = 40.0f * kPi / 180.0f;
        const std::vector<PlacementMatrix> snapped = ApplyPlacementRules(points, rect, ramp, stats);
        bool snapOk = snapped.size() == onRamp;
        for (const PlacementMatrix& m : snapped) {
            snapOk = snapOk && nearly(m[13], m[12] * tan30, 1e-3f);
        }
        check(snapOk, "rules.snap");

        ramp.heightMin = 5.0f;
        const std::vector<PlacementMatrix> high = ApplyPlacementRules(points, rect, ramp, stats);
        // Same yaw/scale for the survivors as without the height rule.
        std::vector<PlacementMatrix> expected;
        for (const PlacementMatrix& m : snapped) {
            if (m[13] >= 5.0f) {
                expected.push_back(m);
            }
        }
        check(high.size() == onRampHigh && high == expected, "rules.height");
        ramp.heightMin = -std::numeric_limits<float>::infinity();

        // align=1: local +Y along the ramp normal, rows orthogonal and of length scale.
        ramp.alignToNormal = 1.0f;
        ramp.scaleMin = 2.0f;
        ramp.scaleMax = 2.0f;
        const std::vector<PlacementMatrix> aligned = ApplyPlacementRules(points, rect, ramp, stats);
        const float rampNormal[3] = { -std::sin(kPi / 6.0f), std::cos(kPi / 6.0f), 0.0f };
        bool alignOk = aligned.size() == onRamp;
        for (const PlacementMatrix& m : aligned) {
            const float dotUp = (m[4] * rampNormal[0] + m[5] * rampNormal[1] + m[6] * rampNormal[2]) / 2.0f;
            const float dotXY = m[0] * m[4] + m[1] * m[5] + m[2] * m[6];
            const float dotYZ = m[4] * m[8] + m[5] * m[9] + m[6] * m[10];
            const float lengthX = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
            alignOk = alignOk && nearly(dotUp, 1.0f, 1e-4f) && nearly(dotXY, 0.0f, 1e-3f) && nearly(dotYZ, 0.0f, 1e-3f)
                   && nearly(lengthX, 2.0f, 1e-4f);
        }
        check(alignOk, "rules.align");

        return passed;
    }
}
