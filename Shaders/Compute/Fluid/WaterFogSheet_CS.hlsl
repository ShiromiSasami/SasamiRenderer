//
// WaterFogSheet_CS.hlsl (FG-1a)
// A thin fog sheet over the water heightfield: 2D density d and velocity u (xz) on a collocated grid,
// stepped as a small stable-fluids solver (Stam 1999, "Stable Fluids"; GPU layout after Harris 2004,
// GPU Gems ch. 38). One step = CS_Advect, CS_Divergence, N x CS_Jacobi, CS_Project (WaterFogSheet.cpp).
//
// Bindings (root descriptors):
//   b0 : WaterFogSimCB
//   t0 : g_stateIn   (d, ux, uz, 0) of the previous step
//   u0 : g_stateOut  (d, ux, uz, 0) of this step
//   u1 : g_pressureIn, u2 : g_pressureOut (Jacobi ping-pong, swapped from C++)
//   u3 : g_divergence
//
// Boundaries: the grid is open water. Velocity and density are clamped at the edges (zero gradient),
// pressure is 0 outside (Dirichlet), so a uniform wind passes through unchanged.
//

struct WindSource
{
    float4 positionRadius;
    float4 velocity;   // xyz already carries the envelope
};

cbuffer WaterFogSimCB : register(b0)
{
    float  g_originX;
    float  g_originZ;
    float  g_cellSize;
    float  g_invCellSize;
    uint   g_countX;
    uint   g_countZ;
    float  g_dt;
    float  g_windRelax;   // 1 - exp(-dt / windTau)
    float  g_decay;       // exp(-dt / tau)
    float  g_rate;        // density generated per second
    float  g_noise;       // 0..1 patchiness of the generation
    float  g_time;
    float  g_surfaceHeight;
    uint   g_reset;
    uint   g_windCount;
    float  g_pad0;
    float4 g_ambientWind;
    WindSource g_winds[8];
    // Offset 336: projected voxel wind (Render::VoxelWindGridGpu), dims.w = 0 = off.
    float4 g_voxelWindGrid;
    uint4  g_voxelWindDims;
    float4 g_voxelWindParams;
};

StructuredBuffer<float4>   g_stateIn     : register(t0);
RWStructuredBuffer<float4> g_stateOut    : register(u0);
RWStructuredBuffer<float>  g_pressureIn  : register(u1);
RWStructuredBuffer<float>  g_pressureOut : register(u2);
RWStructuredBuffer<float>  g_divergence  : register(u3);
// Projected voxel wind (voxel.wind.overlay), root SRVs 6-9. Read only while g_voxelWindDims.w != 0.
StructuredBuffer<float>    g_sdf : register(t1);
StructuredBuffer<float>    g_u   : register(t2);
StructuredBuffer<float>    g_v   : register(t3);
StructuredBuffer<float>    g_w   : register(t4);
#include "Compute/Fluid/VoxelWindSampling.hlsli"

uint CellIndex(int x, int z)
{
    const uint cx = (uint)clamp(x, 0, (int)g_countX - 1);
    const uint cz = (uint)clamp(z, 0, (int)g_countZ - 1);
    return cz * g_countX + cx;
}

// Same kernel as the water current and the smoke (FluidHeightfield_CS WindAt).
float3 WindAt(float3 worldPos)
{
    float3 wind = g_ambientWind.xyz;
    for (uint i = 0; i < g_windCount; ++i)
    {
        const float3 d = worldPos - g_winds[i].positionRadius.xyz;
        const float r = g_winds[i].positionRadius.w;
        const float q = dot(d, d) / (r * r);
        const float k = q < 1.0f ? (1.0f - q) * (1.0f - q) : 0.0f;
        wind += k * g_winds[i].velocity.xyz;
    }
    float3 voxelWind;
    if (SampleVoxelWind(g_voxelWindGrid, g_voxelWindDims, g_voxelWindParams, worldPos, voxelWind))
    {
        wind += voxelWind;
    }
    return wind;
}

float4 CatmullRomWeights(float t)
{
    const float t2 = t * t;
    const float t3 = t2 * t;
    return 0.5f * float4(-t3 + 2.0f * t2 - t,
                         3.0f * t3 - 5.0f * t2 + 2.0f,
                         -3.0f * t3 + 4.0f * t2 + t,
                         t3 - t2);
}

// Density at a continuous cell position: bicubic Catmull-Rom clamped to the 2x2 min/max, as the
// water current's state resampling (FluidHeightfield_CS SampleStateCubic).
float SampleDensityCubic(float2 cellPos)
{
    const float2 p = clamp(cellPos, float2(0.0f, 0.0f), float2(g_countX - 1, g_countZ - 1));
    const int2 i = (int2)floor(p);
    const float2 f = p - (float2)i;
    const float4 wx = CatmullRomWeights(f.x);
    const float4 wz = CatmullRomWeights(f.y);
    float result = 0.0f;
    [unroll] for (int dz = 0; dz < 4; ++dz)
    {
        float row = 0.0f;
        [unroll] for (int dx = 0; dx < 4; ++dx)
        {
            row += wx[dx] * g_stateIn[CellIndex(i.x + dx - 1, i.y + dz - 1)].x;
        }
        result += wz[dz] * row;
    }
    const float s00 = g_stateIn[CellIndex(i.x, i.y)].x;
    const float s10 = g_stateIn[CellIndex(i.x + 1, i.y)].x;
    const float s01 = g_stateIn[CellIndex(i.x, i.y + 1)].x;
    const float s11 = g_stateIn[CellIndex(i.x + 1, i.y + 1)].x;
    return clamp(result, min(min(s00, s10), min(s01, s11)), max(max(s00, s10), max(s01, s11)));
}

float2 SampleVelocityBilinear(float2 cellPos)
{
    const float2 p = clamp(cellPos, float2(0.0f, 0.0f), float2(g_countX - 1, g_countZ - 1));
    const int2 i = (int2)floor(p);
    const float2 f = p - (float2)i;
    const float2 a = g_stateIn[CellIndex(i.x, i.y)].yz;
    const float2 b = g_stateIn[CellIndex(i.x + 1, i.y)].yz;
    const float2 c = g_stateIn[CellIndex(i.x, i.y + 1)].yz;
    const float2 d = g_stateIn[CellIndex(i.x + 1, i.y + 1)].yz;
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float SheetHash(float3 p)
{
    p = frac(p * float3(443.8975f, 397.2973f, 491.1871f));
    p += dot(p, p.zxy + 19.19f);
    return frac((p.x + p.y) * p.z);
}

float SheetValueNoise(float3 p)
{
    const float3 i = floor(p);
    const float3 f = frac(p);
    const float3 u = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(lerp(SheetHash(i + float3(0, 0, 0)), SheetHash(i + float3(1, 0, 0)), u.x),
                     lerp(SheetHash(i + float3(0, 1, 0)), SheetHash(i + float3(1, 1, 0)), u.x), u.y),
                lerp(lerp(SheetHash(i + float3(0, 0, 1)), SheetHash(i + float3(1, 0, 1)), u.x),
                     lerp(SheetHash(i + float3(0, 1, 1)), SheetHash(i + float3(1, 1, 1)), u.x), u.y), u.z);
}

// Generation pattern in [0, ~1.6]: two octaves (~3 m and ~1.2 m patches) that drift with the ambient
// wind and evolve with scene time (third coordinate), so a uniform wind moves the source along with the
// fog it already carries instead of streaking it out of fixed spots. Look values.
float GenerationPattern(float2 xz)
{
    const float2 drift = xz - g_ambientWind.xz * g_time;
    const float3 q = float3(drift.x * 0.33f, drift.y * 0.33f, g_time * 0.15f);
    const float n = SheetValueNoise(q) * 0.65f + SheetValueNoise(q * 2.7f + 11.3f) * 0.35f;
    return saturate(n * 2.0f - 0.5f) * 1.6f;
}

[numthreads(8, 8, 1)]
void CS_Advect(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_countX || id.y >= g_countZ) return;
    const uint idx = id.y * g_countX + id.x;
    const float2 xz = float2(g_originX + id.x * g_cellSize, g_originZ + id.y * g_cellSize);
    const float2 wind = WindAt(float3(xz.x, g_surfaceHeight, xz.y)).xz;
    if (g_reset != 0)
    {
        g_stateOut[idx] = float4(0.0f, wind, 0.0f);
        return;
    }
    const float2 u0 = g_stateIn[idx].yz;
    const float2 back = float2(id.xy) - u0 * (g_dt * g_invCellSize);
    float d = SampleDensityCubic(back);
    float2 u = SampleVelocityBilinear(back);
    u += (wind - u) * g_windRelax;
    const float source = g_rate * lerp(1.0f, GenerationPattern(xz), g_noise);
    d = d * g_decay + source * g_dt;
    g_stateOut[idx] = float4(max(d, 0.0f), u, 0.0f);
}

[numthreads(8, 8, 1)]
void CS_Divergence(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_countX || id.y >= g_countZ) return;
    const int x = (int)id.x;
    const int z = (int)id.y;
    const uint idx = id.y * g_countX + id.x;
    const float uL = g_stateOut[CellIndex(x - 1, z)].y;
    const float uR = g_stateOut[CellIndex(x + 1, z)].y;
    const float wD = g_stateOut[CellIndex(x, z - 1)].z;
    const float wU = g_stateOut[CellIndex(x, z + 1)].z;
    g_divergence[idx] = 0.5f * g_invCellSize * ((uR - uL) + (wU - wD));
    if (g_reset != 0)
    {
        g_pressureIn[idx] = 0.0f;   // warm start from 0 on the first step
    }
}

float PressureOrZero(int x, int z)
{
    if (x < 0 || z < 0 || x >= (int)g_countX || z >= (int)g_countZ) return 0.0f;
    return g_pressureIn[(uint)z * g_countX + (uint)x];
}

// Jacobi for lap p = div u: p = (sum of the 4 neighbours - h^2 div) / 4.
[numthreads(8, 8, 1)]
void CS_Jacobi(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_countX || id.y >= g_countZ) return;
    const int x = (int)id.x;
    const int z = (int)id.y;
    const uint idx = id.y * g_countX + id.x;
    const float sum = PressureOrZero(x - 1, z) + PressureOrZero(x + 1, z) + PressureOrZero(x, z - 1) + PressureOrZero(x, z + 1);
    g_pressureOut[idx] = 0.25f * (sum - g_cellSize * g_cellSize * g_divergence[idx]);
}

[numthreads(8, 8, 1)]
void CS_Project(uint3 id : SV_DispatchThreadID)
{
    if (id.x >= g_countX || id.y >= g_countZ) return;
    const int x = (int)id.x;
    const int z = (int)id.y;
    const uint idx = id.y * g_countX + id.x;
    const float2 grad = 0.5f * g_invCellSize * float2(PressureOrZero(x + 1, z) - PressureOrZero(x - 1, z),
                                                      PressureOrZero(x, z + 1) - PressureOrZero(x, z - 1));
    float4 s = g_stateOut[idx];
    s.yz -= grad;
    g_stateOut[idx] = s;
}
