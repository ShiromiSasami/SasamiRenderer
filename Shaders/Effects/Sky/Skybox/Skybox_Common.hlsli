#ifndef SASAMI_SKYBOX_COMMON_HLSLI
#define SASAMI_SKYBOX_COMMON_HLSLI

// Shared camera/marker constants and directional-light marker shading,
// used by both Skybox_HDR_PS.hlsl and Skybox_PS.hlsl.

cbuffer CameraCB : register(b0)
{
    row_major float4x4 u_mvp;
    row_major float4x4 u_world;
    float4 u_directionalLightDir;
    float4 u_directionalLightColor;
    float4 u_skyboxMarkerParams;
    float4 u_skyGradientZenith;  // rgb, a = blend (0 = off)
    float4 u_skyGradientHorizon; // rgb
    float4 u_skyGradientGround;  // rgb
}

// Stylized sky (Effects::SkyGradientSettings): pull the sky toward a zenith / horizon / ground gradient.
// The sqrt makes the horizon band narrow and the zenith colour reach most of the upper sky (a look choice).
float3 ApplySkyGradient(float3 color, float3 sampleDir)
{
    const float blend = u_skyGradientZenith.a;
    if (blend <= 0.0f) {
        return color;
    }
    const float3 gradient = sampleDir.y >= 0.0f
        ? lerp(u_skyGradientHorizon.rgb, u_skyGradientZenith.rgb, sqrt(saturate(sampleDir.y)))
        : lerp(u_skyGradientHorizon.rgb, u_skyGradientGround.rgb, sqrt(saturate(-sampleDir.y)));
    return lerp(color, gradient, saturate(blend));
}

struct PSInput
{
    float4 position : SV_POSITION;
    float3 dir      : TEXCOORD0;
};

float3 ApplyDirectionalLightMarker(float3 color, float3 sampleDir, float markerLerpFactor,
                                    float haloWeight, float discWeight, bool doSaturate)
{
    if (u_skyboxMarkerParams.x <= 0.5 || u_directionalLightColor.a <= 0.0) {
        return color;
    }

    const float3 lightDir = normalize(u_directionalLightDir.xyz);
    const float cosTheta = saturate(dot(sampleDir, lightDir));
    const float discMask = smoothstep(cos(u_skyboxMarkerParams.y), 1.0, cosTheta);
    const float haloMask = smoothstep(cos(u_skyboxMarkerParams.z), 1.0, cosTheta);
    const float3 markerColor =
        lerp(saturate(u_directionalLightColor.rgb), float3(1.0, 1.0, 1.0), markerLerpFactor);

    const float3 result = color + markerColor * ((haloMask * haloWeight) + (discMask * discWeight)) * u_skyboxMarkerParams.w;
    return doSaturate ? saturate(result) : result;
}

// Stage TD-2: stars of the GPU atmosphere, evaluated per screen pixel so they stay sharp points whatever the
// cube resolution (they used to be baked into the 1024^2 sky cube and came out as blurry blobs). Same hashed
// field as AtmosphereSkyCube_CS (one candidate per 0.02 cell of the celestial unit sphere, PCG4D, Jarzynski &
// Olano 2020), but the size follows the pixel footprint: a gaussian of ~0.7 px, so every star covers 1-2 pixels
// at any resolution or field of view. Brightness is heavy-tailed (few bright, many faint). The atmosphere dims
// them with an air-mass estimate of the zenith Rayleigh + Mie optical depth of the Bruneton 2017 atmosphere.
// Parameters ride in u_world (unused by the skybox otherwise): row 0 = axis.xyz, intensity; row 1 = rotation, on,
// twinkle sigma at the zenith, time (s); row 2.x = twinkle period (s, 0 = not looped).
// Twinkle (TD-3b): weak-scintillation intensity is log-normal, I = I0 exp(sigma n - sigma^2/2) with n ~ N(0,1)
// (mean kept at I0); the variance grows as airmass^3 (Young 1967, as cited in Dravins et al. 1997), so
// sigma = sigma0 X^1.5, capped at 1. n(t) is three sinusoids per star with random phases and 2-12 Hz
// frequencies (a stand-in for the turbulence spectrum, not a measured one), quantised to whole cycles per
// period when one is given so a recorded loop repeats.
static const float kSkyStarCellSize = 0.02f;

uint4 SkyStarHash(uint4 v)
{
    v = v * 1664525u + 1013904223u;
    v.x += v.y * v.w;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.w += v.y * v.z;
    v ^= v >> 16u;
    v.x += v.y * v.w;
    v.y += v.z * v.x;
    v.z += v.x * v.y;
    v.w += v.y * v.z;
    return v;
}

float4 SkyStarUnit(uint4 h)
{
    return float4(h >> 8u) * (1.0f / 16777216.0f);
}

// Twinkle factor of the star of cell `bits` at elevation sine `sinElevation` (1 when twinkle is off).
float SkyStarTwinkle(uint3 bits, float sinElevation)
{
    const float sigma0 = u_world[1].z;
    if (sigma0 <= 0.0f) {
        return 1.0f;
    }
    const float airmass = 1.0f / max(sinElevation, 0.04f);
    const float sigma = min(sigma0 * airmass * sqrt(airmass), 1.0f);
    const float period = u_world[2].x;
    // Wrapped to the period first (whole cycles per period, so the wrap is seamless) to keep sin's argument small.
    const float t = period > 0.0f ? u_world[1].w - period * floor(u_world[1].w / period) : u_world[1].w;
    const float4 hf = SkyStarUnit(SkyStarHash(uint4(bits, 2u)));
    const float4 hp = SkyStarUnit(SkyStarHash(uint4(bits, 3u)));
    float n = 0.0f;
    [unroll]
    for (int k = 0; k < 3; ++k) {
        float frequency = 2.0f + 10.0f * hf[k];
        if (period > 0.0f) {
            frequency = max(round(frequency * period), 1.0f) / period;
        }
        n += sin(6.2831853f * (frequency * t + hp[k]));
    }
    // Each sine has variance 1/2, so three sum to 3/2.
    n *= 0.81649658f;
    return exp(sigma * n - 0.5f * sigma * sigma);
}

// Stage TD-3e: BSC5 stars (BrightStarCatalog.h for the packing; the grid constants must match it). Bound at t17
// only while u_world[2].y = 1; never read otherwise (the slot holds the material normal map in other passes).
StructuredBuffer<float4> SkyStarCatalog : register(t17);
static const uint kStarGridWidth = 512;
static const uint kStarGridHeight = 256;

// Approximate star colours per spectral class O B A F G K M (blackbody-like tints, look values, linear).
static const float3 kStarClassColour[7] = {
    float3(0.62f, 0.70f, 1.00f), float3(0.70f, 0.78f, 1.00f), float3(0.90f, 0.92f, 1.00f),
    float3(1.00f, 0.97f, 0.93f), float3(1.00f, 0.91f, 0.78f), float3(1.00f, 0.80f, 0.60f),
    float3(1.00f, 0.66f, 0.42f),
};

// Catalogue stars around `celestial` (rotation-0 world direction). The celestial north pole is `axis`, RA 0
// lies along cross(up, axis) (an arbitrary but fixed choice; the sky's orientation against a real planetarium
// is not checked). Cells are searched +-1 in Dec and as many RA columns as the search radius covers at that
// declination (capped at 16, so stars very near the poles can be missed).
float3 SkyCatalogStars(float3 celestial, float3 axis, float sigma, float sinElevation)
{
    const float3 ref = abs(axis.y) < 0.99f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    const float3 e1 = normalize(cross(ref, axis));
    const float3 e2 = cross(axis, e1);
    const float dec = asin(clamp(dot(celestial, axis), -1.0f, 1.0f));
    float ra = atan2(dot(celestial, e2), dot(celestial, e1));
    ra = ra < 0.0f ? ra + 6.2831853f : ra;

    const float radius = 4.0f * sigma;
    const int cx = int(ra / 6.2831853f * kStarGridWidth);
    const int cy = int((dec + 1.5707963f) / 3.1415927f * kStarGridHeight);
    const float cellRa = 6.2831853f / kStarGridWidth;
    const int span = clamp(int(ceil(radius / (cellRa * max(cos(dec), 1e-3f)))), 1, 16);

    float3 light = float3(0.0f, 0.0f, 0.0f);
    [loop]
    for (int dy = -1; dy <= 1; ++dy) {
        const int y = cy + dy;
        if (y < 0 || y >= int(kStarGridHeight)) {
            continue;
        }
        [loop]
        for (int dx = -span; dx <= span; ++dx) {
            const uint x = uint(cx + dx + int(kStarGridWidth)) % kStarGridWidth;
            const uint cell = uint(y) * kStarGridWidth + x;
            const uint header = asuint(SkyStarCatalog[cell >> 2u][cell & 3u]);
            const uint start = (header >> 4u) + kStarGridWidth * kStarGridHeight / 4u;
            const uint count = header & 15u;
            [loop]
            for (uint k = 0; k < count; ++k) {
                const float4 star = SkyStarCatalog[start + k];
                const float cd = cos(star.y);
                const float3 position = cd * (cos(star.x) * e1 + sin(star.x) * e2) + sin(star.y) * axis;
                const float a = length(celestial - position);
                if (a > radius) {
                    continue;
                }
                light += star.z * kStarClassColour[min(uint(star.w), 6u)] * exp(-(a * a) / (sigma * sigma)) *
                         SkyStarTwinkle(uint3(start + k, 7u, 0u), sinElevation);
            }
        }
    }
    return light;
}

float3 SkyStarField(float3 dir)
{
    if (u_world[1].y < 0.5f || u_world[0].w <= 0.0f || dir.y <= 0.0f) {
        return float3(0.0f, 0.0f, 0.0f);
    }
    // World -> celestial: rotate back about the diurnal axis (Rodrigues).
    const float3 axis = u_world[0].xyz;
    const float angle = -u_world[1].x;
    const float c = cos(angle);
    const float s = sin(angle);
    const float3 celestial = dir * c + cross(axis, dir) * s + axis * (dot(axis, dir) * (1.0f - c));
    // Angular size of this pixel.
    const float footprint = max(length(ddx(dir)) + length(ddy(dir)), 1e-5f) * 0.5f;
    const float sigma = 0.7f * footprint;

    float3 light = float3(0.0f, 0.0f, 0.0f);
    if (u_world[2].y > 0.5f) {
        light = SkyCatalogStars(celestial, axis, sigma, dir.y);
    } else {
        const int3 cell = int3(floor(celestial / kSkyStarCellSize));
        // The pixel may sit next to a cell border, so look at the 2x2x2 cells around it.
        const float3 local = celestial / kSkyStarCellSize - (float3(cell) + 0.5f);
        const int3 stepDir = int3(local.x >= 0.0f ? 1 : -1, local.y >= 0.0f ? 1 : -1, local.z >= 0.0f ? 1 : -1);
        [unroll]
        for (int i = 0; i < 8; ++i) {
            const int3 offset = int3(i & 1, (i >> 1) & 1, (i >> 2) & 1) * stepDir;
            const int3 cid = cell + offset;
            const uint3 bits = asuint(cid);
            const float4 h = SkyStarUnit(SkyStarHash(uint4(bits, 0u)));
            if (h.x >= 0.3f) {
                continue;
            }
            const float4 h2 = SkyStarUnit(SkyStarHash(uint4(bits, 1u)));
            const float3 position = normalize((float3(cid) + 0.5f + (h.yzw - 0.5f) * 0.8f) * kSkyStarCellSize);
            const float a = length(celestial - position);
            if (a > 4.0f * sigma) {
                continue;
            }
            // Few bright, many faint (a steep power of a uniform number ~ a magnitude distribution).
            const float brightness = 0.03f + 3.0f * pow(saturate(h2.x), 10.0f);
            const float3 colour = lerp(float3(1.0f, 0.82f, 0.66f), float3(0.78f, 0.87f, 1.0f), h2.y);
            light += brightness * colour * exp(-(a * a) / (sigma * sigma)) * SkyStarTwinkle(bits, dir.y);
        }
    }
    // Air mass ~ 1 / sin(elevation), capped near the horizon.
    const float3 zenithTau = float3(0.0464f, 0.1085f, 0.2648f) + 0.0053f;
    const float3 transmittance = exp(-zenithTau / max(dir.y, 0.04f));
    return light * transmittance * u_world[0].w;
}

// Stage TD-4a: the moon as a lit sphere per screen pixel (the cube used to hold a flat glowing disc).
// Surface: Lommel-Seeliger, f ~ mu0 / (mu0 + mu), with Hapke's opposition surge B(g) = 1 + B0 / (1 + tan(g/2) / h),
// as in Jensen, Durand, Stark, Premoze, Dorsey & Shirley 2001 ("A Physically-Based Night Sky Model", sec. 4.1);
// the full disc is therefore nearly flat, not limb-darkened like a lambertian ball. Normalised so a full moon
// of albedo a reads a * radiance. Albedo: a hand-placed near-side map (mare centres/radii in selenographic
// degrees from the IAU names: Imbrium, Serenitatis, Tranquillitatis, Crisium, Fecunditatis, Nectaris, Nubium,
// Procellarum, Humorum, Frigoris, Insularum, Cognitum, Vaporum; Tycho and Copernicus as bright spots) with value
// noise for the edges and small craters; highland 0.16, mare ~0.08 (a look, not measured photometry). The face
// is oriented with lunar north toward world up. Earthshine lights the night side at 0.4% (a look value).
// Parameters: u_world[2].z angular radius (0 = off), [2].w radiance, row 3 = toMoon az/el, toSun az/el.
float3 SkyAzimuthElevation(float azimuth, float elevation)
{
    const float c = cos(elevation);
    return float3(c * cos(azimuth), sin(elevation), c * sin(azimuth));
}

float SkyMoonHash(float3 p)
{
    const uint3 q = asuint(int3(floor(p)) + int3(4096, 4096, 4096));
    const float4 h = SkyStarUnit(SkyStarHash(uint4(q, 7u)));
    return h.x;
}

float SkyMoonValueNoise(float3 p)
{
    const float3 i = floor(p);
    const float3 f = p - i;
    const float3 u = f * f * (3.0f - 2.0f * f);
    const float n000 = SkyMoonHash(i);
    const float n100 = SkyMoonHash(i + float3(1, 0, 0));
    const float n010 = SkyMoonHash(i + float3(0, 1, 0));
    const float n110 = SkyMoonHash(i + float3(1, 1, 0));
    const float n001 = SkyMoonHash(i + float3(0, 0, 1));
    const float n101 = SkyMoonHash(i + float3(1, 0, 1));
    const float n011 = SkyMoonHash(i + float3(0, 1, 1));
    const float n111 = SkyMoonHash(i + float3(1, 1, 1));
    return lerp(lerp(lerp(n000, n100, u.x), lerp(n010, n110, u.x), u.y),
                lerp(lerp(n001, n101, u.x), lerp(n011, n111, u.x), u.y), u.z);
}

// p: unit vector in the moon's frame (x east, y north, z toward the earth).
float SkyMoonAlbedo(float3 p)
{
    // lat, lon (deg, east +), radius (deg)
    static const float3 kMaria[13] = {
        float3(33.0f, -16.0f, 17.0f), float3(28.0f, 17.0f, 10.0f), float3(8.5f, 31.0f, 12.0f),
        float3(17.0f, 59.0f, 7.5f), float3(-8.0f, 51.0f, 9.5f), float3(-15.0f, 35.0f, 6.0f),
        float3(-21.0f, -17.0f, 10.0f), float3(18.0f, -57.0f, 22.0f), float3(-24.0f, -39.0f, 6.0f),
        float3(56.0f, 0.0f, 8.0f), float3(7.0f, -31.0f, 8.0f), float3(-10.0f, -23.0f, 6.0f),
        float3(13.0f, 4.0f, 5.0f)
    };
    const float kDeg = 0.0174532925f;
    // Domain warp so the maria get ragged, merging outlines instead of round spots.
    const float3 q = p + 0.12f * (float3(SkyMoonValueNoise(p * 5.0f + 11.0f), SkyMoonValueNoise(p * 5.0f + 23.0f),
                                         SkyMoonValueNoise(p * 5.0f + 37.0f)) - 0.5f);
    const float warp = SkyMoonValueNoise(q * 9.0f) * 0.6f + SkyMoonValueNoise(q * 21.0f) * 0.4f;
    float mare = 0.0f;
    [unroll]
    for (uint k = 0; k < 13; ++k) {
        const float lat = kMaria[k].x * kDeg;
        const float lon = kMaria[k].y * kDeg;
        const float3 centre = float3(cos(lat) * sin(lon), sin(lat), cos(lat) * cos(lon));
        const float angle = acos(clamp(dot(normalize(q), centre), -1.0f, 1.0f)) / kDeg;
        // x1.35: the listed radii are the floors' cores; the dark lava spreads past them and joins neighbours.
        const float edge = 1.35f * kMaria[k].z * (0.7f + 0.6f * warp);
        mare = max(mare, (1.0f - smoothstep(edge * 0.55f, edge * 1.25f, angle)) * (0.75f + 0.25f * warp));
    }
    // Craters / regolith: a few octaves of value noise, stronger on the highlands.
    const float fine = SkyMoonValueNoise(p * 40.0f) * 0.5f + SkyMoonValueNoise(p * 90.0f) * 0.3f +
                       SkyMoonValueNoise(p * 200.0f) * 0.2f;
    float albedo = lerp(0.15f, 0.085f, saturate(mare)) * (0.86f + 0.28f * fine);
    // Bright young craters with ejecta halos.
    const float3 tycho = float3(cos(-43.3f * kDeg) * sin(-11.2f * kDeg), sin(-43.3f * kDeg), cos(-43.3f * kDeg) * cos(-11.2f * kDeg));
    const float3 copernicus = float3(cos(9.6f * kDeg) * sin(-20.1f * kDeg), sin(9.6f * kDeg), cos(9.6f * kDeg) * cos(-20.1f * kDeg));
    const float tA = acos(clamp(dot(p, tycho), -1.0f, 1.0f)) / kDeg;
    const float cA = acos(clamp(dot(p, copernicus), -1.0f, 1.0f)) / kDeg;
    albedo += 0.12f * exp(-tA * tA / 2.0f) + 0.04f * exp(-tA * tA / 40.0f);
    albedo += 0.08f * exp(-cA * cA / 2.0f) + 0.02f * exp(-cA * cA / 20.0f);
    return albedo;
}

// rgb = moon radiance, a = disc coverage (the caller hides the stars behind it).
float4 SkyMoonDisc(float3 dir)
{
    const float radius = u_world[2].z;
    if (radius <= 0.0f || dir.y <= 0.0f) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    const float3 toMoon = SkyAzimuthElevation(u_world[3].x, u_world[3].y);
    const float3 toSun = SkyAzimuthElevation(u_world[3].z, u_world[3].w);
    const float along = dot(dir, toMoon);
    if (along <= 0.0f) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    const float3 offset = dir / along - toMoon;     // tangent-plane offset, length = tan(angle)
    const float tanRadius = tan(radius);
    const float2 footprint2 = float2(length(ddx(dir)), length(ddy(dir)));
    const float footprint = max(0.5f * (footprint2.x + footprint2.y), 1e-6f);
    const float rho = length(offset) / tanRadius;   // 0 centre, 1 limb
    const float coverage = saturate((1.0f - rho) * tanRadius / footprint + 0.5f);
    if (coverage <= 0.0f) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    // Moon frame: z toward the earth, y lunar north ~ world up projected, x east (to the viewer's left of north
    // when facing the moon from the northern hemisphere, as on the real sky).
    const float3 towardEarth = -toMoon;
    float3 north = float3(0.0f, 1.0f, 0.0f) - toMoon * toMoon.y;
    north = dot(north, north) > 1e-8f ? normalize(north) : float3(0.0f, 0.0f, 1.0f);
    const float3 east = cross(towardEarth, north);
    const float3 s = offset / tanRadius;
    const float r2 = min(dot(s, s), 1.0f);
    const float3 normal = normalize(s + towardEarth * sqrt(1.0f - r2));
    const float3 local = float3(dot(normal, east), dot(normal, north), dot(normal, towardEarth));
    const float albedo = SkyMoonAlbedo(local);

    const float mu0 = dot(normal, toSun);
    const float mu = max(dot(normal, towardEarth), 1e-3f);
    const float lommel = mu0 > 0.0f ? 2.0f * mu0 / (mu0 + mu) : 0.0f;
    const float g = acos(clamp(dot(toSun, towardEarth), -1.0f, 1.0f));
    const float surge = (1.0f + 1.0f / (1.0f + tan(0.5f * min(g, 3.0f)) / 0.05f)) * 0.5f;
    const float terminator = smoothstep(-0.02f, 0.03f, mu0);
    const float lit = lommel * surge * terminator + 0.004f;

    const float3 zenithTau = float3(0.0464f, 0.1085f, 0.2648f) + 0.0053f;
    const float3 transmittance = exp(-zenithTau / max(dir.y, 0.04f));
    const float3 tint = float3(1.0f, 0.97f, 0.92f);   // regolith is slightly red
    return float4(u_world[2].w * albedo * lit * coverage * tint * transmittance, coverage);
}

#endif
