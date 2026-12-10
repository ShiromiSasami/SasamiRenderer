#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer::Voxel
{
    // Read error bounds of a wind field stored as NanoVDB grids (GpuWindFieldBuffers::UploadSparse).
    // 0 keeps every value exact.
    struct SparseWindFieldOptions
    {
        float velocityTolerance = 0.0f;   // m/s, MAC u / v / w
        float sdfTolerance = 0.0f;        // voxels
    };

    // Size and accuracy of one lattice stored by BuildSparseLattice.
    struct SparseLatticeStats
    {
        uint64_t denseBytes = 0;    // values.size() * sizeof(float)
        uint64_t sparseBytes = 0;   // the NanoVDB grid
        uint32_t leafCount = 0;     // 8^3 leaves kept; every other block of the lattice is one tile value
        uint32_t tileCount = 0;
        float maxAbsError = 0.0f;   // over every lattice point, read back through the NanoVDB grid
        double buildMs = 0.0;
    };

    // Stores a dense lattice (x fastest, dimX * dimY * dimZ floats) as one NanoVDB float grid
    // (Libraries/nanovdb) in `outWords`: voxel (x, y, z) is lattice point (x, y, z), the layout
    // Shaders/Compute/Voxel/WindFieldSampling.hlsli reads with WIND_FIELD_NANOVDB. An 8^3 block whose
    // values are bit-identical becomes one tile, so tolerance 0 reads back the exact floats (sign of zero
    // included). tolerance > 0 first replaces a block whose values span at most 2 * tolerance by its
    // midrange, so reads differ from `values` by at most `tolerance`. Fails (outError) on a size mismatch
    // or when the read-back check finds a value off by more than that.
    bool BuildSparseLattice(const std::vector<float>& values, uint32_t dimX, uint32_t dimY, uint32_t dimZ, float tolerance,
                            std::vector<uint32_t>& outWords, SparseLatticeStats& outStats, std::string& outError);
}
