//
// SurfaceCacheSunShadow_CS.hlsl
// Surface cache S2: one SWRT shadow ray per card texel toward the sun.
//
// Dispatch: ceil(count / 64) groups of 64 threads, one texel sample per thread.
// The CPU uploads only samples whose normal faces the sun (N.L > 0), so every thread traces.
// Output: 1 = the sun is visible from the texel, 0 = something blocks it (any hit).
// Mirrors GpuSurfaceCacheSunLighter.cpp (SurfaceCacheTexelSampleGpu / SurfaceCacheSunParamsGpu).
//

#include "RayTracing/SWRT/SWRT_Types.hlsli"
#include "RayTracing/SWRT/SWRT_Bindings.hlsli"
#include "RayTracing/SWRT/SWRT_Intersection.hlsli"
#include "RayTracing/SWRT/SWRT_Traversal.hlsli"

struct SurfaceCacheTexelSample
{
    float3 position; // world
    float  pad0;
    float3 normal;   // world, unit, facing the card that captured the texel
    float  pad1;
};

struct SurfaceCacheSunParams
{
    float3 toSun;      // unit, world
    float  normalBias; // world units along the normal
    float  maxDistance;
    uint   count;
    uint   pad0;
    uint   pad1;
};

StructuredBuffer<SurfaceCacheTexelSample> g_samples : register(t6);
StructuredBuffer<SurfaceCacheSunParams>   g_params  : register(t7);
RWStructuredBuffer<uint>                  g_visible : register(u0);

[numthreads(64, 1, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    const SurfaceCacheSunParams params = g_params[0];
    if (dtid.x >= params.count)
        return;

    const SurfaceCacheTexelSample s = g_samples[dtid.x];
    // Offset along the normal (fixed bias) and then by the float-precision offset of the shared
    // ray helper, so the ray does not hit the triangle the texel was captured from.
    const float3 origin = OffsetRay(s.position + s.normal * params.normalBias, s.normal);
    const bool blocked = TraceAnyHit(origin, params.toSun, 0.0f, params.maxDistance);
    g_visible[dtid.x] = blocked ? 0u : 1u;
}
