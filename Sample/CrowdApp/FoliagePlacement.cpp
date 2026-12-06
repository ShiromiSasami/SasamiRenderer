#include "FoliagePlacement.h"
#include "CrowdTerrain.h"

#include "Application/Placement/PlacementRandom.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace SasamiEngine::Sample::Crowd
{
    std::vector<std::vector<PlacementPoint>> AssignFoliageSpecies(const std::vector<PlacementPoint>& points,
                                                                  const std::vector<FoliageSpeciesSpacing>& species,
                                                                  uint32_t seed)
    {
        std::vector<std::vector<PlacementPoint>> kept(species.size());
        float totalWeight = 0.0f;
        float maxDistance = 0.0f;
        for (const FoliageSpeciesSpacing& s : species) {
            totalWeight += (std::max)(s.weight, 0.0f);
            maxDistance = (std::max)(maxDistance, s.minDistance);
        }
        if (points.empty() || !(totalWeight > 0.0f)) {
            return kept;
        }

        // One draw per point, so the species of a point does not depend on the others.
        Application::Placement::PlacementRandom random(seed);
        std::vector<uint32_t> assigned(points.size());
        for (uint32_t& out : assigned) {
            float u = random.NextUnit() * totalWeight;
            out = static_cast<uint32_t>(species.size() - 1);
            for (size_t s = 0; s < species.size(); ++s) {
                const float w = (std::max)(species[s].weight, 0.0f);
                if (u < w) {
                    out = static_cast<uint32_t>(s);
                    break;
                }
                u -= w;
            }
        }

        // Larger species first (stable, so equal distances keep their list order).
        std::vector<uint32_t> order(species.size());
        std::iota(order.begin(), order.end(), 0u);
        std::stable_sort(order.begin(), order.end(), [&species](uint32_t a, uint32_t b) {
            return species[a].minDistance > species[b].minDistance;
        });

        // Hash grid with cells of the largest distance: any conflicting pair is in adjacent cells.
        float minX = points[0].x, minZ = points[0].z, maxX = minX, maxZ = minZ;
        for (const PlacementPoint& p : points) {
            minX = (std::min)(minX, p.x); maxX = (std::max)(maxX, p.x);
            minZ = (std::min)(minZ, p.z); maxZ = (std::max)(maxZ, p.z);
        }
        const float cell = (std::max)(maxDistance, 1e-3f);
        const int32_t cellsX = static_cast<int32_t>((maxX - minX) / cell) + 1;
        const int32_t cellsZ = static_cast<int32_t>((maxZ - minZ) / cell) + 1;
        struct Kept { float x, z, minDistance; };
        std::vector<std::vector<Kept>> grid(static_cast<size_t>(cellsX) * static_cast<size_t>(cellsZ));

        for (const uint32_t s : order) {
            const float d = species[s].minDistance;
            for (size_t i = 0; i < points.size(); ++i) {
                if (assigned[i] != s) {
                    continue;
                }
                const PlacementPoint& p = points[i];
                const int32_t gx = (std::min)(static_cast<int32_t>((p.x - minX) / cell), cellsX - 1);
                const int32_t gz = (std::min)(static_cast<int32_t>((p.z - minZ) / cell), cellsZ - 1);
                bool clear = true;
                for (int32_t z = (std::max)(gz - 1, 0); clear && z <= (std::min)(gz + 1, cellsZ - 1); ++z) {
                    for (int32_t x = (std::max)(gx - 1, 0); clear && x <= (std::min)(gx + 1, cellsX - 1); ++x) {
                        for (const Kept& k : grid[static_cast<size_t>(z) * cellsX + x]) {
                            const float need = (std::max)(d, k.minDistance);
                            const float dx = k.x - p.x, dz = k.z - p.z;
                            if (dx * dx + dz * dz < need * need) {
                                clear = false;
                                break;
                            }
                        }
                    }
                }
                if (clear) {
                    grid[static_cast<size_t>(gz) * cellsX + gx].push_back({ p.x, p.z, d });
                    kept[s].push_back(p);
                }
            }
        }
        return kept;
    }

    int RunFoliageSelfTest(std::string& failed)
    {
        int passed = 0;
        auto check = [&](bool ok, const char* name) {
            if (ok) {
                ++passed;
            } else {
                failed += failed.empty() ? name : std::string(",") + name;
            }
        };

        const std::vector<FoliageSpeciesSpacing> species = { { 1.0f, 4.0f }, { 4.0f, 1.0f }, { 2.0f, 1.0f } };
        const Application::Placement::PlacementRect rect{ -30.0f, -30.0f, 30.0f, 30.0f };
        const std::vector<PlacementPoint> points =
            Application::Placement::PoissonDiskPoints(rect, 1.0f, 11u, Application::Placement::kMaxRulePlacements);
        const auto kept = AssignFoliageSpecies(points, species, 5u);

        bool spaced = true;
        size_t total = 0;
        for (size_t a = 0; a < kept.size(); ++a) {
            total += kept[a].size();
            for (size_t b = a; b < kept.size(); ++b) {
                const float need = (std::max)(species[a].minDistance, species[b].minDistance);
                for (size_t i = 0; i < kept[a].size(); ++i) {
                    for (size_t j = (a == b ? i + 1 : 0); j < kept[b].size(); ++j) {
                        const float dx = kept[a][i].x - kept[b][j].x, dz = kept[a][i].z - kept[b][j].z;
                        spaced = spaced && (dx * dx + dz * dz >= need * need * 0.9999f);
                    }
                }
            }
        }
        check(spaced, "pairSpacing");
        check(kept.size() == 3 && !kept[0].empty() && !kept[1].empty() && !kept[2].empty(), "everySpecies");
        check(total > 0 && total <= points.size(), "subsetOfPoints");

        const auto again = AssignFoliageSpecies(points, species, 5u);
        bool same = again.size() == kept.size();
        for (size_t s = 0; same && s < kept.size(); ++s) {
            same = again[s].size() == kept[s].size()
                && std::equal(again[s].begin(), again[s].end(), kept[s].begin(),
                              [](const PlacementPoint& l, const PlacementPoint& r) { return l.x == r.x && l.z == r.z; });
        }
        check(same, "deterministic");

        CrowdTerrain terrain;
        terrain.Generate(17u, 64.0f, 6.0f, 3u);
        bool exact = true;
        for (uint32_t z = 0; z < terrain.Resolution(); ++z) {
            for (uint32_t x = 0; x < terrain.Resolution(); ++x) {
                const float wx = terrain.MinX() + terrain.CellSize() * static_cast<float>(x);
                const float wz = terrain.MinZ() + terrain.CellSize() * static_cast<float>(z);
                const float h = terrain.Heights()[static_cast<size_t>(z) * terrain.Resolution() + x];
                exact = exact && std::fabs(terrain.HeightAt(wx, wz) - h) < 1e-4f;
            }
        }
        check(exact, "terrainAtSamples");
        // Both triangles of a cell meet on the (x+1, z)-(x, z+1) diagonal.
        const float c = terrain.CellSize();
        const float mx = terrain.MinX() + 3.5f * c, mz = terrain.MinZ() + 5.5f * c;
        check(std::fabs(terrain.HeightAt(mx - 1e-3f, mz - 1e-3f) - terrain.HeightAt(mx + 1e-3f, mz + 1e-3f)) < 1e-2f,
              "terrainDiagonal");
        check(std::fabs(terrain.HeightAt(0.0f, 0.0f)) < 1e-4f && terrain.MinHeight() <= terrain.MaxHeight(),
              "terrainCentreZero");
        return passed;
    }
}
