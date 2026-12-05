// LensFlareRayTraced_PS.hlsl -- shades the ghost mesh traced by LensFlareRayTraced_VS.hlsl.
//
// Follows CAPCOM Open Conference Professional 2023, "Ray Tracing Lens Flare" (RE Engine team):
// a ghost's shape is the aperture stop as seen through the rest of the lens, so this pass only
// needs to clip the mesh to the diaphragm's polygon and shade it with the intensity the trace
// already computed -- no shape or placement logic lives here, unlike LensFlare_PS.hlsl's other
// two modes, both of which build a ghost's shape/position directly in the pixel shader.
//
// The aperture-plane coordinate arrives already normalised by the stop's physical radius (see the
// VS), so this file never needs the lens table's numbers duplicated into it -- the VS's array
// stays the single source of truth for the lens design.

cbuffer LensFlareCB : register(b0)
{
    row_major float4x4 u_unused0; // camera-CB layout padding, unused by this pass
    row_major float4x4 u_unused1; // camera-CB layout padding, unused by this pass
    float4 u_flareParams;         // xy: light position in UV space, z: intensity, w: aspect ratio (w/h)
    float4 u_flareTint;           // rgb: light colour, w: aperture blade count
    float4 u_flareMode;           // x: mode, y: grid resolution N (vertices per side), z: ghost path count
};

// Regular polygon signed distance, after Inigo Quilez's 2D distance function collection
// (https://iquilezles.org/articles/distfunctions2d/) -- the same shape LensFlare_PS.hlsl's
// procedural mode uses for its diaphragm, reused here rather than shared via #include (this
// project's shaders do not use includes) so the two files stay independently compilable. Keep
// them in sync if the polygon shape is ever revisited. Negative inside.
float SdRegularPolygon(float2 p, float radius, float bladeCount)
{
    const float an = 3.141592653589793f / bladeCount;
    const float2 acs = float2(cos(an), sin(an));

    float bn = fmod(atan2(p.x, p.y) + 6.283185307179586f, 2.0f * an) - an;
    p = length(p) * float2(cos(bn), abs(sin(bn)));
    p -= radius * acs;
    p.y += clamp(-p.y, 0.0f, radius * acs.y);
    return length(p) * sign(p.x);
}

// Area of the regular polygon SdRegularPolygon draws (radius is its circumradius).
float RegularPolygonArea(float radius, float bladeCount)
{
    return 0.5f * bladeCount * radius * radius * sin(6.283185307179586f / bladeCount);
}

float4 PSMain(float4 position : SV_POSITION, float2 aperturePosition : TEXCOORD0, float intensity : TEXCOORD1,
              float2 entryMm : TEXCOORD2, float2 sensorMm : TEXCOORD3,
              nointerpolation float sunImageOverPupil : TEXCOORD4) : SV_TARGET
{
    const float bladeCount = max(u_flareTint.w, 3.0f);

    // aperturePosition is already normalised to the stop's own radius, so the shape below is
    // tested against a canonical disc rather than the lens table's physical aperture radius.
    // Slightly under 1.0 so the polygon's corners, which extend past its inscribed radius, do not
    // get clipped by the normalisation.
    const float apertureShapeRadius = 0.72f;
    const float edgeSoftness = 0.05f;

    const float d = SdRegularPolygon(aperturePosition, apertureShapeRadius, bladeCount);
    if (d > edgeSoftness)
    {
        discard;
    }

    // Soft edge in the same normalised units as the polygon test -- there is no texel to match
    // since this shape comes from the trace, not a texture.
    const float edge = saturate(1.0f - smoothstep(-edgeSoftness, edgeSoftness, d));

    // Brightness relative to the sun's own image, all from the trace except one exposure number.
    // `intensity` is the two surfaces' Fresnel product (see the VS). The Jacobian of pupil-to-
    // sensor is the entrance-pupil area this pixel's patch of sensor collects: large where the
    // trace compressed the grid, small where it fanned out, so a spread ghost is dimmer by exactly
    // the factor its area grew. Hardware derivatives make this free -- the alternative was tracing
    // two extra rays per vertex.
    const float entryArea = abs(ddx(entryMm).x * ddy(entryMm).y - ddx(entryMm).y * ddy(entryMm).x);
    const float sensorArea = abs(ddx(sensorMm).x * ddy(sensorMm).y - ddx(sensorMm).y * ddy(sensorMm).x);
    const float jacobian = entryArea / max(sensorArea, 1e-12f);

    // The sun's direct image takes all the light through the open pupil -- the diaphragm polygon
    // scaled to the entrance pupil -- and squeezes it into the sun's disc. A ghost pixel over a
    // sun-image pixel is therefore R1 * R2 * jacobian * (sun image area / open pupil area).
    const float openStopFraction = RegularPolygonArea(apertureShapeRadius, bladeCount) / 3.141592653589793f;
    const float ghostOverSunImage = intensity * jacobian * sunImageOverPupil / openStopFraction;

    // Exposure: the sun's luminance (about 1.6e9 cd/m^2) over the display white of a daylight
    // exposure, taken as a white diffuse surface under 1e5 lx of sunlight (1e5 / pi, about
    // 3.2e4 cd/m^2). The ghosts are a fraction of a percent squared of the sun, and only show at
    // all because the sun is this far past white. u_flareParams.z stays as the artistic knob.
    const float kSunOverDisplayWhite = 5.0e4f;
    const float brightness = ghostOverSunImage * kSunOverDisplayWhite * edge;
    const float3 colour = u_flareTint.rgb * brightness * max(u_flareParams.z, 0.0f);

    // Premultiplied alpha: reads as additive without a separate blend-mode switch.
    return float4(colour, saturate(brightness));
}
