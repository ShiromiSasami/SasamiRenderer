//
// WindFieldSampling.hlsli
// Projected wind field lookups shared by WindParticleStep_CS (6c-1) and MolecularBodyStep_CS (2b-3a-2):
// trilinear samples of the voxel SDF and the MAC velocity lattices, spelled op by op (`precise`) as
// SampleLattice / SampleSdfTrilinear / StaggeredVelocityGrid::Sample on the CPU. Moved out of
// WindParticleStep_CS unchanged. The includer declares the field buffers first:
//   StructuredBuffer<float> g_sdf, g_u, g_v, g_w (SDF in voxel units, u / v / w MAC faces).
// With WIND_FIELD_NANOVDB defined they are StructuredBuffer<uint> instead, each holding one NanoVDB
// float grid whose voxel (x, y, z) is lattice point (x, y, z) (SparseWindLattice.cpp), read through
// PNanoVDB. The corner values are the same floats, so the interpolation below is unchanged.
// PNanoVDB's buffer is the lattice id (PNANOVDB_BUF_CUSTOM) and the 8 corners are a [loop], so the tree
// walk is compiled once instead of once per buffer and corner (that made a 758 KB shader whose pipeline
// creation stalled the app).
//

#ifdef WIND_FIELD_NANOVDB
#define PNANOVDB_HLSL
#define PNANOVDB_BUF_CUSTOM
#define pnanovdb_buf_t uint
#define pnanovdb_grid_type_t uint
#define PNANOVDB_GRID_TYPE_GET(grid_typeIn, nameIn) pnanovdb_grid_type_constants[grid_typeIn].nameIn

uint pnanovdb_buf_read_uint32(pnanovdb_buf_t which, uint byte_offset)
{
    const uint index = byte_offset >> 2u;
    if (which == 0)
    {
        return g_sdf[index];
    }
    if (which == 1)
    {
        return g_u[index];
    }
    if (which == 2)
    {
        return g_v[index];
    }
    return g_w[index];
}
uint2 pnanovdb_buf_read_uint64(pnanovdb_buf_t which, uint byte_offset)
{
    return uint2(pnanovdb_buf_read_uint32(which, byte_offset), pnanovdb_buf_read_uint32(which, byte_offset + 4u));
}
void pnanovdb_buf_write_uint32(pnanovdb_buf_t which, uint byte_offset, uint value)
{
}
void pnanovdb_buf_write_uint64(pnanovdb_buf_t which, uint byte_offset, uint2 value)
{
}

#include "../../../Libraries/nanovdb/PNanoVDB.h"
#endif

struct WindFieldGrid
{
    float3 origin;
    float  voxelSize;
    float  invVoxelSize;
    uint   dimX;
    uint   dimY;
    uint   dimZ;
};

#ifdef WIND_FIELD_NANOVDB
// Corner values c[0..7] in the order c000, c100, c010, c110, c001, c101, c011, c111 (one accessor, so
// the 8 lookups mostly hit the cached leaf).
void FetchCorners(uint which, uint3 latticeDim, uint3 i0, uint3 i1, out float c[8])
{
    pnanovdb_grid_handle_t grid;
    grid.address.byte_offset = 0;
    const pnanovdb_root_handle_t root = pnanovdb_tree_get_root(which, pnanovdb_grid_get_tree(which, grid));
    pnanovdb_readaccessor_t acc;
    pnanovdb_readaccessor_init(acc, root);
    [loop]
    for (uint n = 0; n < 8; ++n)
    {
        const int3 ijk = int3((n & 1u) != 0 ? i1.x : i0.x, (n & 2u) != 0 ? i1.y : i0.y, (n & 4u) != 0 ? i1.z : i0.z);
        c[n] = pnanovdb_read_float(which, pnanovdb_readaccessor_get_value_address(PNANOVDB_GRID_TYPE_FLOAT, which, acc, ijk));
    }
}
#else
float Fetch(uint which, uint index)
{
    if (which == 0)
    {
        return g_sdf[index];
    }
    if (which == 1)
    {
        return g_u[index];
    }
    if (which == 2)
    {
        return g_v[index];
    }
    return g_w[index];
}

void FetchCorners(uint which, uint3 latticeDim, uint3 i0, uint3 i1, out float c[8])
{
    const uint d0 = latticeDim.x;
    const uint d1 = latticeDim.y;
    c[0] = Fetch(which, i0.x + d0 * (i0.y + d1 * i0.z));
    c[1] = Fetch(which, i1.x + d0 * (i0.y + d1 * i0.z));
    c[2] = Fetch(which, i0.x + d0 * (i1.y + d1 * i0.z));
    c[3] = Fetch(which, i1.x + d0 * (i1.y + d1 * i0.z));
    c[4] = Fetch(which, i0.x + d0 * (i0.y + d1 * i1.z));
    c[5] = Fetch(which, i1.x + d0 * (i0.y + d1 * i1.z));
    c[6] = Fetch(which, i0.x + d0 * (i1.y + d1 * i1.z));
    c[7] = Fetch(which, i1.x + d0 * (i1.y + d1 * i1.z));
}
#endif

// Trilinear sample of lattice `which` (0 sdf, 1 u, 2 v, 3 w) with latticeDim points per axis;
// (gx, gy, gz) is clamped to [0, latticeDim - 1]. Mirrors SampleLattice / SampleSdfTrilinear.
float SampleLattice(uint which, uint3 latticeDim, float gx, float gy, float gz)
{
    precise float g[3];
    g[0] = gx;
    g[1] = gy;
    g[2] = gz;
    uint i0[3];
    uint i1[3];
    precise float frac[3];
    [unroll]
    for (int axis = 0; axis < 3; ++axis)
    {
        const uint dim = latticeDim[axis];
        precise float maxIndex = (float)(dim - 1u);
        precise float lowClamped = max(g[axis], 0.0f);
        precise float c = min(lowClamped, maxIndex);
        precise float f = floor(c);
        i0[axis] = (uint)f;
        i1[axis] = min(i0[axis] + 1u, dim - 1u);
        frac[axis] = c - f;
    }

    float corners[8];
    FetchCorners(which, latticeDim, uint3(i0[0], i0[1], i0[2]), uint3(i1[0], i1[1], i1[2]), corners);
    precise float c000 = corners[0];
    precise float c100 = corners[1];
    precise float c010 = corners[2];
    precise float c110 = corners[3];
    precise float c001 = corners[4];
    precise float c101 = corners[5];
    precise float c011 = corners[6];
    precise float c111 = corners[7];

    precise float t;
    precise float x00;
    precise float x10;
    precise float x01;
    precise float x11;
    t = c100 - c000;
    t = t * frac[0];
    x00 = c000 + t;
    t = c110 - c010;
    t = t * frac[0];
    x10 = c010 + t;
    t = c101 - c001;
    t = t * frac[0];
    x01 = c001 + t;
    t = c111 - c011;
    t = t * frac[0];
    x11 = c011 + t;

    precise float y0;
    precise float y1;
    t = x10 - x00;
    t = t * frac[1];
    y0 = x00 + t;
    t = x11 - x01;
    t = t * frac[1];
    y1 = x01 + t;

    t = y1 - y0;
    t = t * frac[2];
    precise float result = y0 + t;
    return result;
}

bool WindFieldContains(WindFieldGrid sp, float3 p)
{
    precise float dims[3];
    dims[0] = (float)sp.dimX;
    dims[1] = (float)sp.dimY;
    dims[2] = (float)sp.dimZ;
    [unroll]
    for (int axis = 0; axis < 3; ++axis)
    {
        precise float low = sp.origin[axis];
        precise float extent = dims[axis] * sp.voxelSize;
        precise float high = low + extent;
        if (p[axis] < low || p[axis] > high)
        {
            return false;
        }
    }
    return true;
}

float WindFieldDistance(WindFieldGrid sp, float3 p)
{
    precise float vx = p.x - sp.origin.x;
    vx = vx * sp.invVoxelSize;
    precise float vy = p.y - sp.origin.y;
    vy = vy * sp.invVoxelSize;
    precise float vz = p.z - sp.origin.z;
    vz = vz * sp.invVoxelSize;
    precise float sx = vx - 0.5f;
    precise float sy = vy - 0.5f;
    precise float sz = vz - 0.5f;
    precise float s = SampleLattice(0, uint3(sp.dimX, sp.dimY, sp.dimZ), sx, sy, sz);
    precise float d = s * sp.voxelSize;
    return d;
}

float3 WindFieldVelocity(WindFieldGrid sp, float3 p)
{
    precise float vx = p.x - sp.origin.x;
    vx = vx * sp.invVoxelSize;
    precise float vy = p.y - sp.origin.y;
    vy = vy * sp.invVoxelSize;
    precise float vz = p.z - sp.origin.z;
    vz = vz * sp.invVoxelSize;
    precise float vxh = vx - 0.5f;
    precise float vyh = vy - 0.5f;
    precise float vzh = vz - 0.5f;
    precise float3 result;
    result.x = SampleLattice(1, uint3(sp.dimX + 1u, sp.dimY, sp.dimZ), vx, vyh, vzh);
    result.y = SampleLattice(2, uint3(sp.dimX, sp.dimY + 1u, sp.dimZ), vxh, vy, vzh);
    result.z = SampleLattice(3, uint3(sp.dimX, sp.dimY, sp.dimZ + 1u), vxh, vyh, vz);
    return result;
}
