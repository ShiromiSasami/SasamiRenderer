//
// WindHaze_CS.hlsl (FG-2)
// Wide-area haze: a coarse 3D density field in a window centred on the camera, carried by the wind.
// One step per frame (WindHazeField.cpp): semi-Lagrangian advection of d (Stam 1999; trilinear, like the
// low-resolution media of UE / Frostbite volumetric fog are resampled), generation and dissipation.
// The wind is used as given (no pressure projection): the voxel wind is already divergence free and
// the haze carries no velocity of its own.
//
// Bindings (root descriptors):
//   b0 : WindHazeSimCB
//   t0 : g_stateIn   header + density of the previous step (window at g_prevOrigin)
//   u0 : g_stateOut  header + density of this step (window at g_origin)
//   t1-t4 : projected voxel wind (VoxelWindSampling.hlsli)
//
// State layout (StructuredBuffer<float>, read by VolumetricFog_Common.hlsli WindHazeExtinction):
//   [0..2] window origin (centre of cell 0), [3] 1 / cell, [4..6] cell counts (asuint),
//   [7] extinction per unit density (1/m), [8..15] unused, then d at HEADER + (z * countY + y) * countX + x.
//

struct WindSource
{
    float4 positionRadius;
    float4 velocity;   // xyz already carries the envelope
};

cbuffer WindHazeSimCB : register(b0)
{
    float4 g_origin;        // xyz window origin, w cell size
    float4 g_prevOrigin;    // xyz previous window origin, w 1 / cell size
    uint4  g_count;         // xyz cells, w reset (1 = previous state undefined)
    float4 g_params;        // x dt, y exp(-dt / tau), z rate, w noise
    float4 g_shape;         // x time, y 1 / height, z base height, w tau
    float4 g_ambientWind;   // xyz, w extinction per unit density
    uint4  g_windCount;     // x
    WindSource g_winds[8];
    // Offset 368: projected voxel wind (Render::VoxelWindGridGpu), dims.w = 0 = off.
    float4 g_voxelWindGrid;
    uint4  g_voxelWindDims;
    float4 g_voxelWindParams;
};

static const uint HAZE_HEADER = 16;

StructuredBuffer<float>   g_stateIn  : register(t0);
RWStructuredBuffer<float> g_stateOut : register(u0);
StructuredBuffer<float>   g_sdf : register(t1);
StructuredBuffer<float>   g_u   : register(t2);
StructuredBuffer<float>   g_v   : register(t3);
StructuredBuffer<float>   g_w   : register(t4);
#include "Compute/Fluid/VoxelWindSampling.hlsli"

// Same kernel as the water current, the smoke and the water fog sheet (WaterFogSheet_CS WindAt).
float3 WindAt(float3 worldPos)
{
    float3 wind = g_ambientWind.xyz;
    for (uint i = 0; i < g_windCount.x; ++i)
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

float HazeHash(float3 p)
{
    p = frac(p * float3(443.8975f, 397.2973f, 491.1871f));
    p += dot(p, p.zxy + 19.19f);
    return frac((p.x + p.y) * p.z);
}

float HazeValueNoise(float3 p)
{
    const float3 i = floor(p);
    const float3 f = frac(p);
    const float3 u = f * f * (3.0f - 2.0f * f);
    return lerp(lerp(lerp(HazeHash(i + float3(0, 0, 0)), HazeHash(i + float3(1, 0, 0)), u.x),
                     lerp(HazeHash(i + float3(0, 1, 0)), HazeHash(i + float3(1, 1, 0)), u.x), u.y),
                lerp(lerp(HazeHash(i + float3(0, 0, 1)), HazeHash(i + float3(1, 0, 1)), u.x),
                     lerp(HazeHash(i + float3(0, 1, 1)), HazeHash(i + float3(1, 1, 1)), u.x), u.y), u.z);
}

// Generated density per second at p: rate x patches x height profile. The patches (~12 m and ~4.5 m,
// look values) drift with the ambient wind and evolve slowly, so a uniform wind moves the source along
// with the haze it already carries; local winds (sources, voxel wind) then shear the carried haze.
float HazeSource(float3 p)
{
    const float3 drift = p - g_ambientWind.xyz * g_shape.x;
    const float3 q = drift * (1.0f / 12.0f) + float3(0.0f, g_shape.x * 0.02f, 0.0f);
    const float n = HazeValueNoise(q) * 0.65f + HazeValueNoise(q * 2.7f + 7.1f) * 0.35f;
    const float pattern = saturate(n * 2.0f - 0.5f) * 1.6f;
    const float profile = exp(-max(p.y - g_shape.z, 0.0f) * g_shape.y);
    return g_params.z * lerp(1.0f, pattern, g_params.w) * profile;
}

uint CellIndex(uint3 c)
{
    return HAZE_HEADER + (c.z * g_count.y + c.y) * g_count.x + c.x;
}

// Previous density at a continuous cell position of the previous window (trilinear, inside it).
float SamplePrevious(float3 cellPos)
{
    const int3 i = (int3)floor(cellPos);
    const float3 f = cellPos - (float3)i;
    const uint3 a = (uint3)i;
    const uint3 b = min(a + 1u, g_count.xyz - 1u);
    const float c000 = g_stateIn[CellIndex(uint3(a.x, a.y, a.z))];
    const float c100 = g_stateIn[CellIndex(uint3(b.x, a.y, a.z))];
    const float c010 = g_stateIn[CellIndex(uint3(a.x, b.y, a.z))];
    const float c110 = g_stateIn[CellIndex(uint3(b.x, b.y, a.z))];
    const float c001 = g_stateIn[CellIndex(uint3(a.x, a.y, b.z))];
    const float c101 = g_stateIn[CellIndex(uint3(b.x, a.y, b.z))];
    const float c011 = g_stateIn[CellIndex(uint3(a.x, b.y, b.z))];
    const float c111 = g_stateIn[CellIndex(uint3(b.x, b.y, b.z))];
    return lerp(lerp(lerp(c000, c100, f.x), lerp(c010, c110, f.x), f.y),
                lerp(lerp(c001, c101, f.x), lerp(c011, c111, f.x), f.y), f.z);
}

[numthreads(4, 4, 4)]
void CS_Advect(uint3 id : SV_DispatchThreadID)
{
    if (any(id >= g_count.xyz)) return;
    if (all(id == 0u))
    {
        g_stateOut[0] = g_origin.x;
        g_stateOut[1] = g_origin.y;
        g_stateOut[2] = g_origin.z;
        g_stateOut[3] = g_prevOrigin.w;
        g_stateOut[4] = asfloat(g_count.x);
        g_stateOut[5] = asfloat(g_count.y);
        g_stateOut[6] = asfloat(g_count.z);
        g_stateOut[7] = g_ambientWind.w;
    }
    const float3 p = g_origin.xyz + float3(id) * g_origin.w;
    const float source = HazeSource(p);
    if (g_count.w != 0u)
    {
        g_stateOut[CellIndex(id)] = source * g_shape.w;   // steady state rate * tau
        return;
    }
    const float3 back = p - WindAt(p) * g_params.x;
    const float3 prevCell = (back - g_prevOrigin.xyz) * g_prevOrigin.w;
    float d;
    if (all(prevCell >= 0.0f) && all(prevCell <= float3(g_count.xyz) - 1.0f))
    {
        d = SamplePrevious(prevCell);
    }
    else
    {
        d = HazeSource(back) * g_shape.w;   // inflow from outside the window: its steady state
    }
    g_stateOut[CellIndex(id)] = max(d * g_params.y + source * g_params.x, 0.0f);
}
