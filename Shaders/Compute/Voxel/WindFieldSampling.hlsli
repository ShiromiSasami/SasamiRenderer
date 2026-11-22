//
// WindFieldSampling.hlsli
// Projected wind field lookups shared by WindParticleStep_CS (6c-1) and MolecularBodyStep_CS (2b-3a-2):
// trilinear samples of the voxel SDF and the MAC velocity lattices, spelled op by op (`precise`) as
// SampleLattice / SampleSdfTrilinear / StaggeredVelocityGrid::Sample on the CPU. Moved out of
// WindParticleStep_CS unchanged. The includer declares the field buffers first:
//   StructuredBuffer<float> g_sdf, g_u, g_v, g_w (SDF in voxel units, u / v / w MAC faces).
//

struct WindFieldGrid
{
    float3 origin;
    float  voxelSize;
    float  invVoxelSize;
    uint   dimX;
    uint   dimY;
    uint   dimZ;
};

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

    const uint d0 = latticeDim.x;
    const uint d1 = latticeDim.y;
    precise float c000 = Fetch(which, i0[0] + d0 * (i0[1] + d1 * i0[2]));
    precise float c100 = Fetch(which, i1[0] + d0 * (i0[1] + d1 * i0[2]));
    precise float c010 = Fetch(which, i0[0] + d0 * (i1[1] + d1 * i0[2]));
    precise float c110 = Fetch(which, i1[0] + d0 * (i1[1] + d1 * i0[2]));
    precise float c001 = Fetch(which, i0[0] + d0 * (i0[1] + d1 * i1[2]));
    precise float c101 = Fetch(which, i1[0] + d0 * (i0[1] + d1 * i1[2]));
    precise float c011 = Fetch(which, i0[0] + d0 * (i1[1] + d1 * i1[2]));
    precise float c111 = Fetch(which, i1[0] + d0 * (i1[1] + d1 * i1[2]));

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
