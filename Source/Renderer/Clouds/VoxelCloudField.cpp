#include "Renderer/Clouds/VoxelCloudField.h"

#include "Common/Jobs/ParallelFor.h"
#include "Renderer/Clouds/TileableNoise.h"
#include "Renderer/Voxel/VoxelDistanceTransform.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace SasamiEngine::Renderer::Clouds
{
    namespace
    {
        float Saturate(float v)
        {
            return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        }

        float Lerp(float a, float b, float t)
        {
            return a + (b - a) * t;
        }

        float InvertedWorleyFbm(float x, float y, float z, uint32_t cells, uint32_t seed)
        {
            return 0.625f * (1.0f - PeriodicWorley3(x, y, z, cells, seed)) +
                   0.25f * (1.0f - PeriodicWorley3(x, y, z, cells * 2u, seed + 101u)) +
                   0.125f * (1.0f - PeriodicWorley3(x, y, z, cells * 4u, seed + 202u));
        }

        // Stretch one interleaved channel so its 2nd..98th percentile spans [0, 1].
        void StretchChannel(std::vector<float>& texels, uint32_t channel)
        {
            const size_t count = texels.size() / 4;
            if (count < 2) {
                return;
            }
            std::vector<float> values(count);
            for (size_t i = 0; i < count; ++i) {
                values[i] = texels[i * 4 + channel];
            }
            const size_t lowIndex = count * 2 / 100;
            const size_t highIndex = count * 98 / 100;
            std::nth_element(values.begin(), values.begin() + lowIndex, values.end());
            const float low = values[lowIndex];
            std::nth_element(values.begin(), values.begin() + highIndex, values.end());
            const float high = values[highIndex];
            if (!(high > low)) {
                return;
            }
            for (size_t i = 0; i < count; ++i) {
                float& v = texels[i * 4 + channel];
                v = Saturate((v - low) / (high - low));
            }
        }

        // PCG32 step, for the synthetic cloud layout.
        float NextUnit(uint64_t& state)
        {
            state = state * 6364136223846793005ull + 1442695040888963407ull;
            const uint32_t xorshifted = static_cast<uint32_t>(((state >> 18u) ^ state) >> 27u);
            const uint32_t rot = static_cast<uint32_t>(state >> 59u);
            const uint32_t value = (xorshifted >> rot) | (xorshifted << ((32u - rot) & 31u));
            return static_cast<float>(value >> 8) * (1.0f / 16777216.0f);
        }
    }

    VoxelCloudNoise BakeVoxelCloudNoise(uint32_t size, uint32_t seed)
    {
        const auto start = std::chrono::steady_clock::now();
        VoxelCloudNoise noise;
        if (size == 0) {
            return noise;
        }
        noise.size = size;
        noise.texels.assign(static_cast<size_t>(size) * size * size * 4, 0.0f);
        const float inv = 1.0f / static_cast<float>(size);
        Common::JobSystem::ParallelFor(size, [&](uint32_t z) {
            for (uint32_t y = 0; y < size; ++y) {
                for (uint32_t x = 0; x < size; ++x) {
                    const float px = (static_cast<float>(x) + 0.5f) * inv;
                    const float py = (static_cast<float>(y) + 0.5f) * inv;
                    const float pz = (static_cast<float>(z) + 0.5f) * inv;
                    float* texel = noise.texels.data() + ((static_cast<size_t>(z) * size + y) * size + x) * 4;
                    texel[0] = PeriodicPerlinFbm3(px, py, pz, 4u, 3u, seed);
                    texel[1] = PeriodicPerlinFbm3(px, py, pz, 8u, 3u, seed + 1u);
                    texel[2] = InvertedWorleyFbm(px, py, pz, 4u, seed + 2u);
                    texel[3] = InvertedWorleyFbm(px, py, pz, 8u, seed + 3u);
                }
            }
        });
        for (uint32_t channel = 0; channel < 4; ++channel) {
            StretchChannel(noise.texels, channel);
        }
        noise.bakeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return noise;
    }

    void SampleVoxelCloudNoise(const VoxelCloudNoise& noise, float u, float v, float w, float out[4])
    {
        out[0] = out[1] = out[2] = out[3] = 0.0f;
        if (noise.size == 0) {
            return;
        }
        const int32_t size = static_cast<int32_t>(noise.size);
        const float coords[3] = { u * static_cast<float>(size) - 0.5f, v * static_cast<float>(size) - 0.5f,
                                  w * static_cast<float>(size) - 0.5f };
        int32_t i0[3];
        int32_t i1[3];
        float f[3];
        for (int axis = 0; axis < 3; ++axis) {
            const float base = std::floor(coords[axis]);
            f[axis] = coords[axis] - base;
            int32_t i = static_cast<int32_t>(base) % size;
            if (i < 0) {
                i += size;
            }
            i0[axis] = i;
            i1[axis] = (i + 1) % size;
        }
        for (int corner = 0; corner < 8; ++corner) {
            const int32_t x = (corner & 1) ? i1[0] : i0[0];
            const int32_t y = (corner & 2) ? i1[1] : i0[1];
            const int32_t z = (corner & 4) ? i1[2] : i0[2];
            const float weight = ((corner & 1) ? f[0] : 1.0f - f[0]) * ((corner & 2) ? f[1] : 1.0f - f[1]) *
                                 ((corner & 4) ? f[2] : 1.0f - f[2]);
            const float* texel = noise.texels.data() + ((static_cast<size_t>(z) * size + y) * size + x) * 4;
            for (int c = 0; c < 4; ++c) {
                out[c] += texel[c] * weight;
            }
        }
    }

    void BuildVoxelCloudFields(const Voxel::OccupancyBitGrid& occupancy, const Voxel::VoxelGridDesc& desc,
                               float typeBottom, float typeTop, VoxelCloudFields& out)
    {
        out = VoxelCloudFields{};
        out.desc = desc;
        Voxel::BuildSignedDistanceField(occupancy, out.sdf);
        const uint32_t dimX = occupancy.DimX();
        const uint32_t dimY = occupancy.DimY();
        const uint32_t dimZ = occupancy.DimZ();
        const size_t count = static_cast<size_t>(occupancy.VoxelCount());
        out.density.assign(count, 0.0f);
        out.type.assign(count, typeBottom);

        uint32_t lo[3] = { dimX, dimY, dimZ };
        uint32_t hi[3] = { 0, 0, 0 };
        for (uint32_t z = 0; z < dimZ; ++z) {
            for (uint32_t y = 0; y < dimY; ++y) {
                for (uint32_t x = 0; x < dimX; ++x) {
                    if (occupancy.Test(x, y, z)) {
                        out.density[(static_cast<size_t>(z) * dimY + y) * dimX + x] = 1.0f;
                        ++out.occupied;
                        const uint32_t p[3] = { x, y, z };
                        for (int axis = 0; axis < 3; ++axis) {
                            lo[axis] = std::min(lo[axis], p[axis]);
                            hi[axis] = std::max(hi[axis], p[axis]);
                        }
                    }
                }
            }
        }
        if (out.occupied == 0) {
            return;
        }
        for (int axis = 0; axis < 3; ++axis) {
            out.occupiedMin[axis] = lo[axis];
            out.occupiedMax[axis] = hi[axis];
        }
        const uint32_t lowRow = lo[1];
        const uint32_t highRow = hi[1];
        // The density is read trilinearly, so on its own it would fade to 0 half a voxel outside the
        // occupied set and cut off any profile outset. Grow it outward by max over the 6 neighbours,
        // DENSITY_DILATION passes (enough for outset <= MAX_PROFILE_OUTSET).
        std::vector<float> next = out.density;
        for (uint32_t pass = 0; pass < DENSITY_DILATION; ++pass) {
            for (uint32_t z = 0; z < dimZ; ++z) {
                for (uint32_t y = 0; y < dimY; ++y) {
                    for (uint32_t x = 0; x < dimX; ++x) {
                        const size_t i = (static_cast<size_t>(z) * dimY + y) * dimX + x;
                        float v = out.density[i];
                        if (x > 0) v = std::max(v, out.density[i - 1]);
                        if (x + 1 < dimX) v = std::max(v, out.density[i + 1]);
                        if (y > 0) v = std::max(v, out.density[i - dimX]);
                        if (y + 1 < dimY) v = std::max(v, out.density[i + dimX]);
                        if (z > 0) v = std::max(v, out.density[i - static_cast<size_t>(dimX) * dimY]);
                        if (z + 1 < dimZ) v = std::max(v, out.density[i + static_cast<size_t>(dimX) * dimY]);
                        next[i] = v;
                    }
                }
            }
            out.density.swap(next);
        }
        const float span = static_cast<float>(std::max(highRow - lowRow, 1u));
        for (uint32_t z = 0; z < dimZ; ++z) {
            for (uint32_t y = 0; y < dimY; ++y) {
                const float h = Saturate((static_cast<float>(y) - static_cast<float>(lowRow)) / span);
                const float type = Lerp(typeBottom, typeTop, h);
                for (uint32_t x = 0; x < dimX; ++x) {
                    out.type[(static_cast<size_t>(z) * dimY + y) * dimX + x] = type;
                }
            }
        }
    }

    Voxel::VoxelGridDesc OccupiedBoundsDesc(const VoxelCloudFields& fields, uint32_t margin)
    {
        Voxel::VoxelGridDesc desc = fields.desc;
        if (fields.occupied == 0) {
            return desc;
        }
        const uint32_t dims[3] = { fields.desc.dimX, fields.desc.dimY, fields.desc.dimZ };
        uint32_t size[3];
        for (int axis = 0; axis < 3; ++axis) {
            const uint32_t low = fields.occupiedMin[axis] > margin ? fields.occupiedMin[axis] - margin : 0u;
            const uint32_t high = std::min(fields.occupiedMax[axis] + margin + 1u, dims[axis]);
            desc.origin[axis] = fields.desc.origin[axis] + static_cast<float>(low) * fields.desc.voxelSize;
            size[axis] = high - low;
        }
        desc.dimX = size[0];
        desc.dimY = size[1];
        desc.dimZ = size[2];
        return desc;
    }

    bool BuildSyntheticCumulus(const SyntheticCumulusSettings& settings, Voxel::OccupancyBitGrid& outOccupancy,
                               Voxel::VoxelGridDesc& outDesc, uint32_t& outBaseRow)
    {
        if (settings.res < 16 || settings.voxelSize <= 0.0f) {
            return false;
        }
        const uint32_t dimX = settings.res;
        const uint32_t dimY = settings.res / 2;
        const uint32_t dimZ = settings.res;
        const uint32_t pad = 4;
        outBaseRow = pad;
        outDesc = Voxel::VoxelGridDesc{};
        outDesc.voxelSize = settings.voxelSize;
        outDesc.dimX = dimX;
        outDesc.dimY = dimY;
        outDesc.dimZ = dimZ;
        outDesc.origin[0] = settings.baseCentre[0] - 0.5f * static_cast<float>(dimX) * settings.voxelSize;
        outDesc.origin[1] = settings.baseCentre[1] - static_cast<float>(pad) * settings.voxelSize;
        outDesc.origin[2] = settings.baseCentre[2] - 0.5f * static_cast<float>(dimZ) * settings.voxelSize;
        outOccupancy.Reset(dimX, dimY, dimZ);

        // Look layout (by eye): puffs spread around the centre, later ones sit higher, so the
        // union reads as a cumulus with a flat base and a domed top.
        const float res = static_cast<float>(settings.res);
        const float centre = 0.5f * res;
        const float baseY = static_cast<float>(pad);
        uint64_t state = 0x853c49e6748fea9bull ^ (static_cast<uint64_t>(settings.seed) * 0x9E3779B97F4A7C15ull);
        struct Puff { float x, y, z, r; };
        std::vector<Puff> puffs;
        const uint32_t puffCount = std::max(settings.puffs, 1u);
        for (uint32_t i = 0; i < puffCount; ++i) {
            const float rise = static_cast<float>(i) / static_cast<float>(puffCount);
            const float spread = 0.28f * res * (1.0f - 0.6f * rise);
            Puff puff;
            puff.r = res * (0.09f + 0.07f * NextUnit(state)) * (1.0f + 0.4f * (1.0f - rise));
            puff.x = centre + (NextUnit(state) * 2.0f - 1.0f) * spread;
            puff.z = centre + (NextUnit(state) * 2.0f - 1.0f) * spread;
            puff.y = baseY + puff.r * 0.4f + rise * (static_cast<float>(dimY) - baseY - 2.0f * puff.r - 2.0f) *
                                                   (0.6f + 0.4f * NextUnit(state));
            puff.y = std::max(puff.y, baseY + 0.25f * puff.r);
            puffs.push_back(puff);
        }
        const float topLimit = static_cast<float>(dimY) - static_cast<float>(pad);
        for (uint32_t z = pad; z + pad < dimZ; ++z) {
            for (uint32_t y = pad; static_cast<float>(y) < topLimit; ++y) {
                for (uint32_t x = pad; x + pad < dimX; ++x) {
                    const float px = static_cast<float>(x) + 0.5f;
                    const float py = static_cast<float>(y) + 0.5f;
                    const float pz = static_cast<float>(z) + 0.5f;
                    for (const Puff& puff : puffs) {
                        const float dx = px - puff.x;
                        const float dy = py - puff.y;
                        const float dz = pz - puff.z;
                        if (dx * dx + dy * dy + dz * dz < puff.r * puff.r) {
                            outOccupancy.Set(x, y, z);
                            break;
                        }
                    }
                }
            }
        }
        return outOccupancy.CountOccupied() > 0;
    }

    float DimensionalProfile(float sdf, const VoxelCloudShapeSettings& shape)
    {
        const float depth = std::max(shape.profileDepth, 1.0e-3f);
        return Saturate((ProfileOutset(shape) - sdf) / depth);
    }

    float UprezDensity(float profile, float type, const float noise[4])
    {
        if (profile <= 0.0f) {
            return 0.0f;
        }
        const float wispy = Lerp(noise[0], noise[1], profile);
        const float billowy = Lerp(0.3f * noise[2], 0.3f * noise[3], std::pow(profile, 0.25f));
        const float composite = Lerp(wispy, billowy, Saturate(type));
        // remap(profile, composite, 1, 0, 1); the guard only matters when composite reaches 1.
        const float denominator = std::max(1.0f - composite, 1.0e-4f);
        return Saturate((profile - composite) / denominator);
    }

    float SampleVoxelScalarTrilinear(const std::vector<float>& values, uint32_t dimX, uint32_t dimY, uint32_t dimZ,
                                     float vx, float vy, float vz)
    {
        if (dimX == 0 || dimY == 0 || dimZ == 0 || values.empty()) {
            return 0.0f;
        }
        const uint32_t dims[3] = { dimX, dimY, dimZ };
        const float p[3] = { vx - 0.5f, vy - 0.5f, vz - 0.5f };
        uint32_t i0[3];
        uint32_t i1[3];
        float f[3];
        for (int axis = 0; axis < 3; ++axis) {
            const float limit = static_cast<float>(dims[axis] - 1);
            const float u = p[axis] < 0.0f ? 0.0f : (p[axis] > limit ? limit : p[axis]);
            const float base = std::floor(u);
            i0[axis] = static_cast<uint32_t>(base);
            i1[axis] = std::min(i0[axis] + 1, dims[axis] - 1);
            f[axis] = u - base;
        }
        auto at = [&](uint32_t x, uint32_t y, uint32_t z) {
            return values[(static_cast<size_t>(z) * dimY + y) * dimX + x];
        };
        const float x00 = Lerp(at(i0[0], i0[1], i0[2]), at(i1[0], i0[1], i0[2]), f[0]);
        const float x10 = Lerp(at(i0[0], i1[1], i0[2]), at(i1[0], i1[1], i0[2]), f[0]);
        const float x01 = Lerp(at(i0[0], i0[1], i1[2]), at(i1[0], i0[1], i1[2]), f[0]);
        const float x11 = Lerp(at(i0[0], i1[1], i1[2]), at(i1[0], i1[1], i1[2]), f[0]);
        return Lerp(Lerp(x00, x10, f[1]), Lerp(x01, x11, f[1]), f[2]);
    }

    float SampleVoxelCloudDensity(const VoxelCloudFields& fields, const VoxelCloudNoise& noise,
                                  const VoxelCloudShapeSettings& shape, float vx, float vy, float vz, float* outSdf)
    {
        const Voxel::SignedDistanceGrid& sdfGrid = fields.sdf;
        const float dimX = static_cast<float>(sdfGrid.DimX());
        const float dimY = static_cast<float>(sdfGrid.DimY());
        const float dimZ = static_cast<float>(sdfGrid.DimZ());
        if (fields.Empty() || vx < 0.0f || vy < 0.0f || vz < 0.0f || vx > dimX || vy > dimY || vz > dimZ) {
            if (outSdf) {
                *outSdf = fields.Empty() ? 0.0f : sdfGrid.NoFeatureDistance();
            }
            return 0.0f;
        }
        const float sdf = SampleVoxelScalarTrilinear(sdfGrid.Values(), sdfGrid.DimX(), sdfGrid.DimY(), sdfGrid.DimZ(),
                                                     vx, vy, vz);
        if (outSdf) {
            *outSdf = sdf;
        }
        const float profile = DimensionalProfile(sdf, shape);
        if (profile <= 0.0f) {
            return 0.0f;
        }
        const float voxelDensity = SampleVoxelScalarTrilinear(fields.density, sdfGrid.DimX(), sdfGrid.DimY(),
                                                              sdfGrid.DimZ(), vx, vy, vz);
        const float type = shape.typeOverride >= 0.0f
            ? shape.typeOverride
            : SampleVoxelScalarTrilinear(fields.type, sdfGrid.DimX(), sdfGrid.DimY(), sdfGrid.DimZ(), vx, vy, vz);
        const float invTile = 1.0f / std::max(shape.noiseTile, 1.0e-3f);
        float n[4];
        SampleVoxelCloudNoise(noise, vx * invTile, vy * invTile, vz * invTile, n);
        return UprezDensity(profile, type, n) * voxelDensity * shape.densityScale;
    }
}
