// OceanRippleSampling.hlsli
// Reads the tiling ripple slope field of OceanSurfaceRenderPass (LoopedRippleField on the CPU: res^2 float2
// (dh/dx, dh/dz), row-major in z, texel i at x = i * patch / res) and turns its curvature into caustic focusing.
// Shared by OceanSurface_PS (per-pixel normals) and DeferredLighting_PS (caustics on receivers, 4e-2).
// The includer defines OCEAN_RIPPLE_BUFFER as the name of its StructuredBuffer<float2> before including.

#ifndef OCEAN_RIPPLE_BUFFER
#error "Define OCEAN_RIPPLE_BUFFER (StructuredBuffer<float2>) before including OceanRippleSampling.hlsli"
#endif

// Rotation of the second, rescaled tap that hides the tiling (both shaders must agree).
static const float kRippleSecondAngle = 0.61f;
static const float kWaterEtaAirToWater = 1.0f / 1.33f;

uint RippleWrapIndex(int v, int res)
{
    return (uint)(((v % res) + res) % res);
}

// Bilinear, wrapping sample of the slope field at world xz.
float2 SampleRippleSlope(float2 xz, float patch, uint res)
{
    const int r = (int)res;
    // Texel i sits at x = i * patch / res (LoopedRippleField), so no half-texel shift.
    const float2 p = xz / patch * (float)res;
    const float2 i0 = floor(p);
    const float2 f = p - i0;
    const int x0 = (int)i0.x;
    const int z0 = (int)i0.y;
    const uint xa = RippleWrapIndex(x0, r);
    const uint xb = RippleWrapIndex(x0 + 1, r);
    const uint za = RippleWrapIndex(z0, r);
    const uint zb = RippleWrapIndex(z0 + 1, r);
    const float2 s00 = OCEAN_RIPPLE_BUFFER[za * res + xa];
    const float2 s10 = OCEAN_RIPPLE_BUFFER[za * res + xb];
    const float2 s01 = OCEAN_RIPPLE_BUFFER[zb * res + xa];
    const float2 s11 = OCEAN_RIPPLE_BUFFER[zb * res + xb];
    return lerp(lerp(s00, s10, f.x), lerp(s01, s11, f.x), f.y);
}

// Central differences of the slope field one texel apart: (dsx/dx, dsx/dz, dsz/dx, dsz/dz).
float4 SampleRippleCurvature(float2 xz, float patch, uint res)
{
    const float texel = patch / (float)res;
    const float2 ex = float2(texel, 0.0f);
    const float2 ez = float2(0.0f, texel);
    const float2 dx = SampleRippleSlope(xz + ex, patch, res) - SampleRippleSlope(xz - ex, patch, res);
    const float2 dz = SampleRippleSlope(xz + ez, patch, res) - SampleRippleSlope(xz - ez, patch, res);
    return float4(dx.x, dz.x, dx.y, dz.y) / (2.0f * texel);
}

// 1 while a texel covers at least 4 pixels' worth of footprint, 0 once it is as small as one.
float RippleFade(float texel, float footprint)
{
    return saturate((4.0f * texel - footprint) / (3.0f * texel));
}

// Ripple curvature H of both taps at surface point xz, weighted (w1 * fade1, w2 * fade2) and scaled.
float2x2 SampleRippleHessian(float2 xz, float patch, float patch2, uint res, float tap1, float tap2)
{
    const float c = cos(kRippleSecondAngle);
    const float sn = sin(kRippleSecondAngle);
    const float4 h1 = SampleRippleCurvature(xz, patch, res);
    const float2 rotated = float2(c * xz.x - sn * xz.y, sn * xz.x + c * xz.y);
    const float4 m2 = SampleRippleCurvature(rotated, patch2, res);
    // Tap 2 lives in the rotated frame u = R x: H = R^T M R.
    const float2x2 rot = float2x2(c, -sn, sn, c);
    const float2x2 h2 = mul(transpose(rot), mul(float2x2(m2.x, m2.y, m2.z, m2.w), rot));
    return tap1 * float2x2(h1.x, h1.y, h1.z, h1.w) + tap2 * h2;
}

// Focusing of sunlight refracted by the ripples onto a receiver sunPath metres below the surface (along the
// refracted ray): refraction map x' = x + d (1 - 1/1.33) grad h, area ratio 1/|det J| with J = I + k H,
// capped at maxGain past the first focus. GPU Gems 1 ch.2 traces receiver -> surface the same way.
float RippleCausticGain(float2x2 hessian, float sunPath, float maxGain)
{
    const float k = sunPath * (1.0f - kWaterEtaAirToWater);
    const float detJ = (1.0f + k * hessian[0][0]) * (1.0f + k * hessian[1][1]) - k * k * hessian[0][1] * hessian[1][0];
    return min(1.0f / max(abs(detJ), 1e-4f), maxGain);
}
