#include "Renderer/Voxel/SparseWindLattice.h"

// GridChecksum.h negates an unsigned value on purpose (crc mask) and CreateNanoGrid.h copies the grid name with
// strcpy / strncpy (C4146 / C4996, errors under /sdl). Only NanoVDB's own headers are silenced.
#pragma warning(push)
#pragma warning(disable : 4146 4996)
#include <nanovdb/tools/CreateNanoGrid.h>
#pragma warning(pop)

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

namespace SasamiEngine::inline Renderer::Voxel
{
    namespace
    {
        constexpr uint32_t LEAF_DIM = 8;   // nanovdb leaf: 8^3 voxels

        uint32_t Bits(float v)
        {
            uint32_t b;
            std::memcpy(&b, &v, sizeof(b));
            return b;
        }
    }

    bool BuildSparseLattice(const std::vector<float>& values, uint32_t dimX, uint32_t dimY, uint32_t dimZ, float tolerance,
                            std::vector<uint32_t>& outWords, SparseLatticeStats& outStats, std::string& outError)
    {
        const auto start = std::chrono::steady_clock::now();
        outWords.clear();
        outStats = {};
        const uint64_t count = static_cast<uint64_t>(dimX) * dimY * dimZ;
        constexpr uint32_t MAX_DIM = 1u << 30;
        if (count == 0 || values.size() != count || dimX > MAX_DIM || dimY > MAX_DIM || dimZ > MAX_DIM
            || !(tolerance >= 0.0f) || !std::isfinite(tolerance)) {
            outError = "BuildSparseLattice: empty lattice, size mismatch or bad tolerance";
            return false;
        }
        const auto index = [&](uint32_t x, uint32_t y, uint32_t z) {
            return x + static_cast<uint64_t>(dimX) * (y + static_cast<uint64_t>(dimY) * z);
        };

        nanovdb::tools::build::Grid<float> grid(0.0f, "lattice");
        auto acc = grid.getAccessor();
        std::vector<float> block;
        block.reserve(LEAF_DIM * LEAF_DIM * LEAF_DIM);
        for (uint32_t bz = 0; bz < dimZ; bz += LEAF_DIM) {
            for (uint32_t by = 0; by < dimY; by += LEAF_DIM) {
                for (uint32_t bx = 0; bx < dimX; bx += LEAF_DIM) {
                    const uint32_t ex = (std::min)(bx + LEAF_DIM, dimX);
                    const uint32_t ey = (std::min)(by + LEAF_DIM, dimY);
                    const uint32_t ez = (std::min)(bz + LEAF_DIM, dimZ);
                    block.clear();
                    for (uint32_t z = bz; z < ez; ++z) {
                        for (uint32_t y = by; y < ey; ++y) {
                            for (uint32_t x = bx; x < ex; ++x) {
                                block.push_back(values[index(x, y, z)]);
                            }
                        }
                    }
                    const auto [lo, hi] = std::minmax_element(block.begin(), block.end());
                    if (tolerance > 0.0f && *hi - *lo <= 2.0f * tolerance) {
                        const float mid = *lo + (*hi - *lo) * 0.5f;
                        const bool within = std::all_of(block.begin(), block.end(),
                                                        [&](float v) { return std::fabs(v - mid) <= tolerance; });
                        if (within) {
                            std::fill(block.begin(), block.end(), mid);
                        }
                    }
                    const uint32_t first = Bits(block.front());
                    const bool uniform =
                        std::all_of(block.begin(), block.end(), [&](float v) { return Bits(v) == first; });
                    if (uniform) {
                        // Voxels of the tile beyond the lattice are never read (the samplers clamp).
                        grid.tree().root().template addTile<1>(
                            nanovdb::Coord(static_cast<int>(bx), static_cast<int>(by), static_cast<int>(bz)),
                            block.front(), true);
                        ++outStats.tileCount;
                        continue;
                    }
                    size_t n = 0;
                    for (uint32_t z = bz; z < ez; ++z) {
                        for (uint32_t y = by; y < ey; ++y) {
                            for (uint32_t x = bx; x < ex; ++x) {
                                acc.setValue(nanovdb::Coord(static_cast<int>(x), static_cast<int>(y), static_cast<int>(z)),
                                             block[n++]);
                            }
                        }
                    }
                }
            }
        }

        nanovdb::GridHandle<nanovdb::HostBuffer> handle =
            nanovdb::tools::createNanoGrid(grid, nanovdb::tools::StatsMode::Disable, nanovdb::CheckMode::Disable);
        const nanovdb::NanoGrid<float>* nano = handle.grid<float>();
        if (nano == nullptr || handle.bufferSize() == 0 || handle.bufferSize() % sizeof(uint32_t) != 0) {
            outError = "BuildSparseLattice: NanoVDB grid creation failed";
            return false;
        }

        // Read-back check over the whole lattice (also what the GPU sees: same bytes, same tree walk).
        auto read = nano->getAccessor();
        float maxError = 0.0f;
        uint64_t bitMismatch = 0;
        for (uint32_t z = 0; z < dimZ; ++z) {
            for (uint32_t y = 0; y < dimY; ++y) {
                for (uint32_t x = 0; x < dimX; ++x) {
                    const float expected = values[index(x, y, z)];
                    const float got =
                        read.getValue(nanovdb::Coord(static_cast<int>(x), static_cast<int>(y), static_cast<int>(z)));
                    maxError = (std::max)(maxError, std::fabs(got - expected));
                    bitMismatch += Bits(got) != Bits(expected) ? 1u : 0u;
                }
            }
        }
        if (!(maxError <= tolerance) || (tolerance == 0.0f && bitMismatch != 0)) {
            outError = "BuildSparseLattice: read-back differs from the lattice (maxError " + std::to_string(maxError)
                + ", bit mismatches " + std::to_string(bitMismatch) + ")";
            return false;
        }

        outWords.resize(handle.bufferSize() / sizeof(uint32_t));
        std::memcpy(outWords.data(), handle.data(), handle.bufferSize());
        outStats.denseBytes = count * sizeof(float);
        outStats.sparseBytes = handle.bufferSize();
        outStats.leafCount = nano->tree().nodeCount(0);
        outStats.maxAbsError = maxError;
        outStats.buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return true;
    }
}
