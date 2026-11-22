// WaterCaustics.hlsli
// Stage 4e-2 (CinemaApp): what the CPU-animated ocean does to the sun's direct light at a receiver under it,
// evaluated where the light lands instead of on the water surface. Replaces the old surface-side caustics in
// OceanSurface_PS, which put the bed's pattern on whatever stood in front of the bed (a character got the
// pattern of the sand behind it), lit shadowed and back-facing surfaces, and dimmed nothing behind a blocker.
// Here the factor multiplies the shadowed, N.L-weighted sun term only, so caustics follow the receiver's own
// position, its shadow and its orientation.
//   1. Is the receiver under the water? Compare its height with OceanSurfaceHeightField (bilinear at its xz).
//   2. Walk from the receiver toward the sun along the refracted sun ray (Snell, 1 -> 1.33) up to the surface.
//      One fixed-point step re-reads the surface height at the moved xz. GPU Gems 1 ch.2 (Guardado & Sanchez-Crespo
//      2004) traces receiver -> surface the same way.
//   3. Focusing: 1/|det J| of the ripple refraction map at that surface point (OceanRippleSampling.hlsli), faded
//      by exp(-path / depthFade) for the blur of the sun disc, as before on the surface side.
//   4. Optional Beer-Lambert absorption along the in-water sun path (the water's sigma_a, red goes first).
// Not modelled: the swell's own focusing, light entering through a wave's side, the water surface casting no
// shadow-map shadow. DX12 only (root CBV/SRVs), like the rest of the ocean.

cbuffer WaterCausticsCB : register(b3)
{
    // Packed by Renderer::PushWaterCausticsCB (WaterCausticsConstants layout in Renderer.cpp).
    float4 g_wcRipple;      // x enabled (ripples + heights bound), y patch (m), z second-tap patch (m), w resolution
    float4 g_wcTaps;        // x tap1 weight * strength, y tap2 weight * strength, z caustic strength, w max gain
    float4 g_wcHeights;     // x grid side, y cell size (m), z origin x, w origin z
    float4 g_wcAbsorption;  // rgb sigma_a (1/m) or 0 when sun absorption is off, w depth fade (m)
};

StructuredBuffer<float2> g_wcRippleSlopes : register(t19);
StructuredBuffer<float>  g_wcSurfaceHeights : register(t20);

#define OCEAN_RIPPLE_BUFFER g_wcRippleSlopes
#include "Fluid/OceanRippleSampling.hlsli"

// Bilinear water height at world xz; returns false outside the grid.
bool SampleWaterSurfaceHeight(float2 xz, out float height)
{
    const uint side = (uint)g_wcHeights.x;
    const float2 g = (xz - g_wcHeights.zw) / g_wcHeights.y;
    height = 0.0f;
    if (side < 2 || any(g < 0.0f) || any(g > (float)(side - 1))) {
        return false;
    }
    const float2 i0 = min(floor(g), (float)(side - 2));
    const float2 f = g - i0;
    const uint x0 = (uint)i0.x;
    const uint z0 = (uint)i0.y;
    const float h00 = g_wcSurfaceHeights[z0 * side + x0];
    const float h10 = g_wcSurfaceHeights[z0 * side + x0 + 1];
    const float h01 = g_wcSurfaceHeights[(z0 + 1) * side + x0];
    const float h11 = g_wcSurfaceHeights[(z0 + 1) * side + x0 + 1];
    height = lerp(lerp(h00, h10, f.x), lerp(h01, h11, f.x), f.y);
    return true;
}

// Multiplier for the sun's direct light at worldPos (1 above the water or when off). toLight points to the sun;
// footprint is the pixel's world-space size, used to fade ripples the pixel cannot resolve.
float3 WaterSunTransmission(float3 worldPos, float3 toLight, float footprint)
{
    if (g_wcRipple.x < 0.5f || toLight.y <= 0.0f) {
        return 1.0f.xxx;
    }
    float surface;
    if (!SampleWaterSurfaceHeight(worldPos.xz, surface) || surface <= worldPos.y) {
        return 1.0f.xxx;
    }
    // Refracted sun ray in the water, travelling down; we walk it backwards (up) to the surface.
    const float3 down = refract(-toLight, float3(0.0f, 1.0f, 0.0f), kWaterEtaAirToWater);
    const float3 up = -down;
    float t = (surface - worldPos.y) / max(up.y, 0.05f);
    float2 entry = worldPos.xz + up.xz * t;
    float surfaceAtEntry;
    if (SampleWaterSurfaceHeight(entry, surfaceAtEntry) && surfaceAtEntry > worldPos.y) {
        t = (surfaceAtEntry - worldPos.y) / max(up.y, 0.05f);
        entry = worldPos.xz + up.xz * t;
    }
    // Thin water bends little (same 0.3 m ramp as the surface normals in OceanSurface_PS).
    const float wet = saturate((surface - worldPos.y) / 0.3f);
    const float patch = g_wcRipple.y;
    const float patch2 = g_wcRipple.z;
    const uint res = (uint)g_wcRipple.w;
    const float tap1 = g_wcTaps.x * RippleFade(patch / (float)res, footprint);
    const float tap2 = g_wcTaps.y * RippleFade(patch2 / (float)res, footprint);
    const float2x2 hessian = wet * SampleRippleHessian(entry, patch, patch2, res, tap1, tap2);
    const float gain = RippleCausticGain(hessian, t, g_wcTaps.w);
    const float depthWeight = exp(-t / max(g_wcAbsorption.w, 1e-3f));
    const float focus = 1.0f + g_wcTaps.z * depthWeight * (gain - 1.0f);
    return focus * exp(-g_wcAbsorption.rgb * t);
}
