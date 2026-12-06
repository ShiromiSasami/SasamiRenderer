// LensFlareRayTraced_VS.hlsl -- ghost vertices from an actual traced lens stack.
//
// Follows CAPCOM Open Conference Professional 2023, "Ray Tracing Lens Flare" (RE Engine team).
// Where LensFlare_PS.hlsl's two modes place ghosts either by hand or by a hashed pseudo-random
// scalar along the light vector, this mode does neither: the lens is modelled as a sequence of
// planar and spherical surfaces (ray/quadric intersection is closed-form, so tracing dozens of
// rays per ghost per frame is cheap), a grid is cast through the front element, and wherever that
// grid lands on the sensor -- distorted by the glass it passed through -- IS the ghost's shape.
// Nothing about a ghost's position, size or silhouette is authored or randomised; it all falls
// out of the optics.
//
// A ghost is faint surface reflection that still reaches the sensor, which is only possible after
// an even number of reflections: refract forward to a far surface j, reflect, refract backward to
// a near surface i, reflect again, then refract forward the rest of the way out. Every (i, j) pair
// with i < j is a distinct ghost; SV_InstanceID selects which pair this draw call is tracing (see
// DecodeGhostPath). Intensity is the product of the two surfaces' Fresnel reflectances, and the
// ray's position where it crosses the aperture stop is recorded so the pixel shader can clip the
// ghost to the diaphragm's shape -- both exactly as the talk describes recording during the trace.
//
// Simplifications versus a real optical design, called out here rather than left implicit:
//  - One refractive index per glass (n_d), i.e. no chromatic dispersion; a real lens flare shows
//    coloured fringing on ghosts from wavelength-dependent index, which this does not reproduce.
//  - AR coatings are one quarter-wave MgF2 layer whose normal reflectance is averaged over three
//    wavelengths, with Schlick's angular rise on top (see NormalReflectance), not a per-wavelength
//    angle-dependent thin-film model.
//  - The entry grid is a plain square over the front element's clear aperture, not pupil-weighted
//    or mapped through a disc parameterisation; points outside the physical aperture just vignette
//    to zero intensity instead of being excluded from the mesh.
//  - Ray/sphere root selection always takes the nearer forward intersection, which is only valid
//    for the near-axis field angles a flare uses; a general lens-design tracer would need to
//    disambiguate the two roots more carefully.

cbuffer LensFlareCB : register(b0)
{
    row_major float4x4 u_unused0; // camera-CB layout padding, unused by this pass
    row_major float4x4 u_unused1; // camera-CB layout padding, unused by this pass
    float4 u_flareParams;         // xy: light position in UV space, z: intensity, w: aspect ratio (w/h)
    float4 u_flareTint;           // rgb: light colour, w: aperture blade count
    float4 u_flareMode;           // x: mode, y: grid resolution N (vertices per side), z: ghost path count
};

// A lens surface is either a sphere (curvatureRadius != 0) or a plane (curvatureRadius == 0),
// per the talk's "the lens is a sequence of planes and spheres" simplification -- both are cheap,
// closed-form ray intersections, unlike a general aspheric surface. The fields are the columns of
// an ordinary lens design table, so a prescription can be copied in row by row.
struct LensSurface
{
    float curvatureRadius; // signed radius of curvature in mm, + = centre on the image side; 0 = flat
    float thickness;       // axial distance in mm from this surface's vertex to the next one's
    float indexAfter;      // refractive index (n_d) of the medium after this surface, 1 = air
    float apertureRadius;  // clear radius (semi-diameter) in mm; rays landing outside are vignetted
};

static const uint kSurfaceCount = 11u;
static const uint kApertureStopIndex = 5u;

// Double-Gauss 50 mm f/2 (22 degree half field): Tronnier, US patent 2,673,491, as tabulated in
// W. J. Smith, "Modern Lens Design" p.312 and scaled from 100 mm to 50 mm (the same data as pbrt's
// dgauss.50mm.dat, whose last column is the clear diameter; halved here). It really focuses:
// the paraxial trace in DeriveLens() gives f = 50.4 mm, f/2.03 and a back focus of 36.1 mm, and
// .claude/scenarios/lensflare-raytraced-prescription.py checks that from this table. This array is
// the single place to edit for a different lens; everything else below is derived from it.
//                                 R (mm)   thickness (mm)  n_d     semi-aperture (mm)
static const LensSurface kLensSurfaces[kSurfaceCount] = {
    {  29.475f,  3.76f,   1.670f,  12.60f },  // 0: front element, front face
    {  84.83f,   0.12f,   1.000f,  12.60f },  // 1: front element, back face
    {  19.275f,  4.025f,  1.670f,  11.50f },  // 2: second element, front face
    {  40.77f,   3.275f,  1.699f,  11.50f },  // 3: cemented interface
    {  12.75f,   5.705f,  1.000f,   9.00f },  // 4: doublet, back face
    {   0.0f,    4.5f,    1.000f,   8.55f },  // 5: APERTURE STOP -- flat diaphragm, index unchanged
    { -14.495f,  1.18f,   1.603f,   8.50f },  // 6: rear doublet, front face
    {  40.77f,   6.065f,  1.658f,  10.00f },  // 7: cemented interface
    { -20.385f,  0.19f,   1.000f,  10.00f },  // 8: rear doublet, back face
    { 437.065f,  3.22f,   1.717f,  10.00f },  // 9: rear element, front face
    { -39.73f,   0.0f,    1.000f,  10.00f },  // 10: rear element, back face -> image space (air)
};

// Half the width of a 36 x 24 mm full-frame sensor. The screen's width maps to the sensor's width;
// the height follows the viewport's aspect ratio rather than the sensor's 3:2.
static const float kSensorHalfWidth = 18.0f;
static const float kFrontStandoff = 2.0f; // small gap the entry rays start from, ahead of surface 0
// The sun's angular radius (0.267 degrees). Only used to size the sun's own image on the sensor,
// which is what the ghosts' brightness is measured against (see LensFlareRayTraced_PS.hlsl).
static const float kSunAngularRadius = 0.00465f;

// Axial position of each surface's vertex (front vertex at z = 0), filled by DeriveLens() from the
// thickness column. A per-invocation static, not a table of its own, so the table above stays the
// only place lens data is written down.
static float s_surfaceZ[kSurfaceCount];

struct LensDerived
{
    float focalLength;         // effective focal length, mm
    float sensorZ;             // image plane: last vertex + paraxial back focal distance
    float entrancePupilRadius; // the aperture stop as seen from the front, mm
};

// Paraxial (first-order) trace of a ray parallel to the axis at unit height, y' = y + t*u and
// n'u' = nu - y*c*(n' - n) per surface. Where it crosses the axis is the focus, so the sensor sits
// exactly where this lens forms its image; the ray's height at the stop scales the stop radius
// back to the entrance pupil. A few dozen flops per vertex, cheaper than a constant-buffer round
// trip for numbers that only change when the table above does.
LensDerived DeriveLens()
{
    float z = 0.0f;
    float y = 1.0f;
    float u = 0.0f;
    float n = 1.0f;
    float stopHeight = 1.0f;
    [unroll]
    for (uint s = 0u; s < kSurfaceCount; ++s)
    {
        s_surfaceZ[s] = z;
        if (s == kApertureStopIndex)
        {
            stopHeight = y;
        }
        const float r = kLensSurfaces[s].curvatureRadius;
        const float c = (abs(r) < 1e-6f) ? 0.0f : 1.0f / r;
        const float nAfter = kLensSurfaces[s].indexAfter;
        u = (n * u - y * c * (nAfter - n)) / nAfter;
        n = nAfter;
        y += kLensSurfaces[s].thickness * u;
        z += kLensSurfaces[s].thickness;
    }

    LensDerived lens;
    const float slope = min(u, -1e-6f); // a converging lens leaves the axis-parallel ray heading down
    lens.focalLength = -1.0f / slope;
    lens.sensorZ = s_surfaceZ[kSurfaceCount - 1u] - y / slope;
    lens.entrancePupilRadius = kLensSurfaces[kApertureStopIndex].apertureRadius / max(abs(stopHeight), 1e-6f);
    return lens;
}

static const uint kTotalGhostPaths = kSurfaceCount * (kSurfaceCount - 1u) / 2u;

// Walks every (i, j), i < j < kSurfaceCount pair in a fixed row-major triangular order:
// (0,1), (0,2), ..., (0,N-1), (1,2), ..., (N-2,N-1). Deterministic, so the CPU only needs to send
// how many ghost paths to draw (u_flareMode.z, capped at kTotalGhostPaths), never a table of which
// surface pairs those are.
void DecodeGhostPath(uint pathIndex, out uint i, out uint j)
{
    pathIndex = pathIndex % max(kTotalGhostPaths, 1u);

    uint row = 0u;
    uint rowLength = kSurfaceCount - 1u;
    [loop]
    while (pathIndex >= rowLength && rowLength > 0u)
    {
        pathIndex -= rowLength;
        row += 1u;
        rowLength -= 1u;
    }

    i = row;
    j = row + 1u + pathIndex;
}

// Ray/quadric intersection: closed-form for both the flat and spherical cases, per the talk's
// surface model. `normal` is returned facing against the incoming ray so refract()/reflect() can
// use it directly regardless of which direction the ray is currently travelling.
bool IntersectSurface(float3 rayOrigin, float3 rayDir, float curvatureRadius, float axialZ,
                       out float3 hitPoint, out float3 normal)
{
    hitPoint = rayOrigin;
    normal = float3(0.0f, 0.0f, 1.0f);

    if (abs(curvatureRadius) < 1e-6f)
    {
        // Flat surface (the diaphragm plane): a plane/ray intersection.
        if (abs(rayDir.z) < 1e-6f)
        {
            return false;
        }
        const float t = (axialZ - rayOrigin.z) / rayDir.z;
        if (t < 1e-4f)
        {
            return false;
        }
        hitPoint = rayOrigin + rayDir * t;
        normal = float3(0.0f, 0.0f, -sign(rayDir.z));
        return true;
    }

    // Sphere centred on the optical axis, vertex at (0, 0, axialZ), radius |curvatureRadius|.
    const float3 center = float3(0.0f, 0.0f, axialZ + curvatureRadius);
    const float3 oc = rayOrigin - center;
    const float b = dot(oc, rayDir);
    const float c = dot(oc, oc) - curvatureRadius * curvatureRadius;
    const float discriminant = b * b - c;
    if (discriminant < 0.0f)
    {
        return false;
    }

    const float sq = sqrt(discriminant);
    const float t0 = -b - sq;
    const float t1 = -b + sq;

    // Take the nearer forward root. A general lens-design tracer would need to disambiguate the
    // two sphere roots more carefully; for the near-axis field angles a flare uses, the nearer
    // positive root is always the physically correct surface crossing.
    float t = 1.0e30f;
    bool found = false;
    if (t0 > 1e-4f) { t = t0; found = true; }
    if (t1 > 1e-4f && t1 < t) { t = t1; found = true; }
    if (!found)
    {
        return false;
    }

    hitPoint = rayOrigin + rayDir * t;
    normal = normalize(hitPoint - center);
    if (dot(normal, rayDir) > 0.0f)
    {
        normal = -normal;
    }
    return true;
}

// Every air-glass surface carries a single quarter-wave MgF2 anti-reflection layer tuned to 550 nm,
// the coating Hullin et al. 2011 ("Physically-Based Real-Time Lens Flare Rendering") start from.
// Uncoated glass reflects ~6% per surface, and with that the ten or so ghosts that are wider than
// the frame add up to a white veil over the whole screen (an uncoated lens really does that).
static const float kCoatingIndex = 1.38f;
static const float kCoatingDesignWavelengthNm = 550.0f;

// Normal-incidence reflectance of the interface between n1 and n2. Air-glass: the two-beam thin-film
// formula for the quarter-wave layer (Hecht, Optics, 9.9), averaged over 450 / 550 / 650 nm so the
// ghosts stay achromatic -- the coating's colour cast is not reproduced. Cemented glass-glass
// interfaces are uncoated, and the stop (air on both sides) reflects nothing.
float NormalReflectance(float n1, float n2)
{
    const float nLow = min(n1, n2);
    const float nHigh = max(n1, n2);
    if (nLow > 1.0001f || nHigh < 1.0001f)
    {
        const float r = (n1 - n2) / (n1 + n2);
        return r * r;
    }
    const float r01 = (nLow - kCoatingIndex) / (nLow + kCoatingIndex);
    const float r12 = (kCoatingIndex - nHigh) / (kCoatingIndex + nHigh);
    const float wavelengthsNm[3] = { 450.0f, 550.0f, 650.0f };
    float sum = 0.0f;
    [unroll]
    for (uint k = 0u; k < 3u; ++k)
    {
        // Round-trip phase through a layer of optical thickness design / 4.
        const float c = 2.0f * r01 * r12 * cos(3.141592653589793f * kCoatingDesignWavelengthNm / wavelengthsNm[k]);
        sum += (r01 * r01 + r12 * r12 + c) / (1.0f + r01 * r01 * r12 * r12 + c);
    }
    return sum / 3.0f;
}

// Schlick's angular rise on top of the coated normal reflectance, for unpolarised light -- not the
// full angle-dependent thin-film Fresnel equations, which matter little at flare field angles.
float FresnelSchlick(float cosTheta, float n1, float n2)
{
    const float r0 = NormalReflectance(n1, n2);
    const float x = saturate(1.0f - cosTheta);
    const float x5 = x * x * x * x * x;
    return r0 + (1.0f - r0) * x5;
}

// Refracts through surfaces [surfaceLo, surfaceHi) while travelling in +z. `currentIor` is the
// medium the ray is in when it reaches surfaceLo, and is updated to the medium after surfaceHi-1
// on return. Used both for the initial entry into the lens and for the final leg out to the
// sensor -- the two forward legs either side of a ghost's reflection pair.
void RefractForward(inout float3 rayOrigin, inout float3 rayDir, inout float currentIor,
                     uint surfaceLo, uint surfaceHi, inout float2 aperturePosition, inout float intensity)
{
    [loop]
    for (uint s = surfaceLo; s < surfaceHi; ++s)
    {
        float3 hitPoint, normal;
        if (!IntersectSurface(rayOrigin, rayDir, kLensSurfaces[s].curvatureRadius, s_surfaceZ[s], hitPoint, normal))
        {
            intensity = 0.0f;
            return;
        }

        if (length(hitPoint.xy) > kLensSurfaces[s].apertureRadius)
        {
            // Blocked by the lens barrel. Kept as a zero-intensity vertex rather than an early
            // return so the ghost mesh's topology stays intact for the rasteriser.
            intensity = 0.0f;
        }
        if (s == kApertureStopIndex)
        {
            aperturePosition = hitPoint.xy;
        }

        const float nextIor = kLensSurfaces[s].indexAfter;
        float3 refracted = refract(rayDir, normal, currentIor / nextIor);
        if (dot(refracted, refracted) < 1e-8f)
        {
            // Total internal reflection: past the critical angle no light refracts through.
            // Treated as a (lossless, for simplicity) reflection rather than the NaN direction
            // HLSL's refract() would otherwise hand back.
            refracted = reflect(rayDir, normal);
        }
        rayDir = normalize(refracted);
        rayOrigin = hitPoint;
        currentIor = nextIor;
    }
}

// Mirror of RefractForward for the return leg of a ghost path, between its two reflecting
// surfaces: walks strictly between surfaceHiExclusive and surfaceLoExclusive while travelling -z.
void RefractBackward(inout float3 rayOrigin, inout float3 rayDir, inout float currentIor,
                      uint surfaceHiExclusive, uint surfaceLoExclusive, inout float2 aperturePosition, inout float intensity)
{
    [loop]
    for (int s = int(surfaceHiExclusive) - 1; s > int(surfaceLoExclusive); --s)
    {
        const uint su = uint(s);
        float3 hitPoint, normal;
        if (!IntersectSurface(rayOrigin, rayDir, kLensSurfaces[su].curvatureRadius, s_surfaceZ[su], hitPoint, normal))
        {
            intensity = 0.0f;
            return;
        }

        if (length(hitPoint.xy) > kLensSurfaces[su].apertureRadius)
        {
            intensity = 0.0f;
        }
        if (su == kApertureStopIndex)
        {
            aperturePosition = hitPoint.xy;
        }

        const float before = (su == 0u) ? 1.0f : kLensSurfaces[su - 1u].indexAfter;
        float3 refracted = refract(rayDir, normal, currentIor / before);
        if (dot(refracted, refracted) < 1e-8f)
        {
            refracted = reflect(rayDir, normal);
        }
        rayDir = normalize(refracted);
        rayOrigin = hitPoint;
        currentIor = before;
    }
}

struct VSOutput
{
    float4 position : SV_POSITION;
    float2 aperturePosition : TEXCOORD0; // hit position on the aperture stop, normalised by its radius
    float intensity : TEXCOORD1;         // accumulated Fresnel product for this ghost's reflection pair
    float2 entryMm : TEXCOORD2;          // where this vertex's ray entered the front element, mm
    float2 sensorMm : TEXCOORD3;         // where it landed on the sensor, mm
    // The sun's image area on the sensor over the open entrance pupil's area, both from the lens.
    nointerpolation float sunImageOverPupil : TEXCOORD4;
};

VSOutput VSMain(float2 gridCoord : POSITION0, uint instanceID : SV_InstanceID)
{
    VSOutput output;

    uint i, j;
    DecodeGhostPath(instanceID, i, j);

    const LensDerived lens = DeriveLens();
    const float aspect = max(u_flareParams.w, 0.0001f);
    // Sensor half extents: full-frame width across the screen, height from the viewport's aspect.
    const float2 sensorHalfSize = float2(kSensorHalfWidth, kSensorHalfWidth / aspect);

    // The light's direction of travel, chosen so that its direct (unreflected) image lands exactly
    // on its screen position: a light seen at screen NDC p lies at tan(theta) = p * half / f, its
    // rays travel the opposite way, and the lens forms the inverted image at sensor -p * half, which
    // the 180-degree turn below puts back at p. This, not any randomisation, is what makes a ghost
    // move as the light moves.
    const float2 lightNdc = float2(u_flareParams.x * 2.0f - 1.0f, 1.0f - u_flareParams.y * 2.0f);
    const float2 tanField = -lightNdc * sensorHalfSize / lens.focalLength;
    const float3 incomingDir = normalize(float3(tanField, 1.0f));

    // Entrance-pupil point: centre the [0,1] grid and scale by the front element's clear radius.
    const float2 entryXY = (gridCoord * 2.0f - 1.0f) * kLensSurfaces[0].apertureRadius;

    float3 rayOrigin = float3(entryXY, -kFrontStandoff);
    float3 rayDir = incomingDir;
    float currentIor = 1.0f; // object space is air
    float intensity = 1.0f;
    float2 aperturePosition = float2(0.0f, 0.0f);

    // Pass 1: refract forward from the front element up to (but not through) the far surface j.
    RefractForward(rayOrigin, rayDir, currentIor, 0u, j, aperturePosition, intensity);

    // Reflect at j -- the far surface of the ghost's pair. Only a fraction of a percent of the
    // light bounces here; the rest continues through and belongs to a different ghost (or none).
    {
        float3 hitPoint, normal;
        if (IntersectSurface(rayOrigin, rayDir, kLensSurfaces[j].curvatureRadius, s_surfaceZ[j], hitPoint, normal))
        {
            if (length(hitPoint.xy) > kLensSurfaces[j].apertureRadius)
            {
                intensity = 0.0f;
            }
            if (j == kApertureStopIndex)
            {
                aperturePosition = hitPoint.xy;
            }
            const float cosIncidence = abs(dot(normal, rayDir));
            intensity *= FresnelSchlick(cosIncidence, currentIor, kLensSurfaces[j].indexAfter);
            rayDir = reflect(rayDir, normal);
            rayOrigin = hitPoint;
            // Reflection does not change which medium the ray is in -- it bounces back into the
            // medium it approached from, so currentIor is left untouched here.
        }
        else
        {
            intensity = 0.0f;
        }
    }

    // Pass 2: refract backward from j-1 down to i+1, against the direction of travel.
    RefractBackward(rayOrigin, rayDir, currentIor, j, i, aperturePosition, intensity);

    // Reflect at i -- the near surface of the pair -- sending the ray forward again.
    {
        float3 hitPoint, normal;
        if (IntersectSurface(rayOrigin, rayDir, kLensSurfaces[i].curvatureRadius, s_surfaceZ[i], hitPoint, normal))
        {
            if (length(hitPoint.xy) > kLensSurfaces[i].apertureRadius)
            {
                intensity = 0.0f;
            }
            if (i == kApertureStopIndex)
            {
                aperturePosition = hitPoint.xy;
            }
            const float mediumBeforeI = (i == 0u) ? 1.0f : kLensSurfaces[i - 1u].indexAfter;
            const float cosIncidence = abs(dot(normal, rayDir));
            intensity *= FresnelSchlick(cosIncidence, currentIor, mediumBeforeI);
            rayDir = reflect(rayDir, normal);
            rayOrigin = hitPoint;
            // As at j, reflection keeps the ray in the medium it approached from.
        }
        else
        {
            intensity = 0.0f;
        }
    }

    // Pass 3: refract forward through the remaining surfaces, i+1 .. last, out to the sensor.
    RefractForward(rayOrigin, rayDir, currentIor, i + 1u, kSurfaceCount, aperturePosition, intensity);

    // Sensor plane intersection -- the same maths as IntersectSurface's flat branch, inlined
    // because only the raw hit position is needed here, not a surface normal.
    float3 sensorHit = rayOrigin;
    if (abs(rayDir.z) > 1e-6f)
    {
        const float t = (lens.sensorZ - rayOrigin.z) / rayDir.z;
        sensorHit = rayOrigin + rayDir * t;
    }
    else
    {
        intensity = 0.0f;
    }

    // Sensor -> NDC: the sensor plane is flat and perpendicular to the axis, so this is a plain
    // linear divide by its half-size, not a projection matrix -- there is no camera in this pass,
    // only the lens. Negated because the displayed frame is the sensor image turned 180 degrees.
    const float2 ndc = -sensorHit.xy / sensorHalfSize;

    output.position = float4(ndc, 0.0f, 1.0f);
    // Normalised by the stop's own radius so the pixel shader tests against a canonical disc and
    // never needs this file's physical lens numbers duplicated into it.
    output.aperturePosition = aperturePosition / max(kLensSurfaces[kApertureStopIndex].apertureRadius, 0.0001f);
    output.intensity = max(intensity, 0.0f);

    // Carried so the pixel shader can measure how far the trace stretched this part of the grid:
    // the pupil area per sensor area. A ghost that spreads over more of the sensor must be dimmer
    // there -- the energy that entered through a fixed patch of the pupil is the same however far
    // it fans out. Without that, ghosts compressed near the light pile up additively and blow out.
    output.entryMm = entryXY;
    output.sensorMm = sensorHit.xy;
    const float sunImageRadius = lens.focalLength * tan(kSunAngularRadius);
    output.sunImageOverPupil = (sunImageRadius * sunImageRadius) / (lens.entrancePupilRadius * lens.entrancePupilRadius);
    return output;
}
