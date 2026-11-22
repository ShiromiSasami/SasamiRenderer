// Shared constants, bindings and helpers of the GPU sky atmosphere kernels.
//
// Model: single scattering + a multiple-scattering LUT, after
//   Hillaire 2020, "A Scalable and Production Ready Sky and Atmosphere Rendering Technique"
//   Bruneton & Neyret 2008 / Bruneton 2017, "Precomputed Atmospheric Scattering: a New Implementation"
// Constants (km, per km) are the same as the CPU reference Samples/CinemaApp/CinemaSunsetSky.cpp.
//
// Positions are relative to the planet centre: a viewer at altitude h sits at (0, bottom + h, 0).
// World space is +y up, so the planet "up" axis is y.
//
// Every kernel that includes this file declares its own output UAV at u0.

#ifndef ATMOSPHERE_COMMON_HLSLI
#define ATMOSPHERE_COMMON_HLSLI

cbuffer AtmosphereConstants : register(b0)
{
    float4 g_sun;        // xyz toSun (unit, world), w mieScale
    float4 g_sunIllum;   // rgb sun illuminance at top of atmosphere, w skyScale
    float4 g_moon;       // xyz toMoon (unit, world), w groundAlbedo
    float4 g_moonIllum;  // rgb moon illuminance, w viewer altitude in km
    float4 g_stars;      // x starIntensity, y starRotation (rad), z horizonBlend, w light disc radius (rad)
    float4 g_starAxis;   // xyz star rotation axis (unit), w disc radiance cap per unit illuminance
    uint4  g_size;       // x,y output size (texels per face for cubes), z source size (downsample), w first cube face (IBL time slice)
    float4 g_filter;     // x roughness, y sky cube mip count, z sky cube face size, w sample count
};

Texture2D<float4>      g_transmittanceLut : register(t0);
Texture2D<float4>      g_multiScatLut     : register(t1);
Texture2D<float4>      g_skyViewLut       : register(t2);
TextureCube<float4>    g_skyCube          : register(t3);
Texture2DArray<float4> g_downsampleSrc    : register(t4);
SamplerState           g_linearClamp      : register(s0);

static const float kPi = 3.1415926535f;

static const float kBottomRadius = 6360.0f;
static const float kTopRadius = 6460.0f;

static const float3 kRayleighScattering = float3(5.802e-3f, 13.558e-3f, 33.1e-3f);
static const float kRayleighScaleHeight = 8.0f;
static const float kMieScattering = 3.996e-3f;
static const float kMieExtinction = 4.40e-3f;
static const float kMieScaleHeight = 1.2f;
static const float kMieG = 0.8f;
static const float3 kOzoneAbsorption = float3(0.650e-3f, 1.881e-3f, 0.085e-3f);
static const float kOzoneCenterAltitude = 25.0f;
static const float kOzoneHalfWidth = 15.0f;

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------

// Smallest non-negative t with |p + t d| = radius (sphere at the origin, d unit), or -1.
float RaySphereIntersectNearest(float3 p, float3 d, float radius)
{
    const float b = dot(p, d);
    const float c = dot(p, p) - radius * radius;
    const float disc = b * b - c;
    if (disc < 0.0f) {
        return -1.0f;
    }
    const float s = sqrt(disc);
    const float t0 = -b - s;
    const float t1 = -b + s;
    if (t0 >= 0.0f) {
        return t0;
    }
    if (t1 >= 0.0f) {
        return t1;
    }
    return -1.0f;
}

// Largest intersection parameter, or -1 when it is behind the origin or missed.
float RaySphereIntersectFar(float3 p, float3 d, float radius)
{
    const float b = dot(p, d);
    const float c = dot(p, p) - radius * radius;
    const float disc = b * b - c;
    if (disc < 0.0f) {
        return -1.0f;
    }
    const float t1 = -b + sqrt(disc);
    return (t1 >= 0.0f) ? t1 : -1.0f;
}

// ---------------------------------------------------------------------------
// Medium
// ---------------------------------------------------------------------------

struct MediumSample
{
    float3 sigmaSR;  // Rayleigh scattering
    float  sigmaSM;  // Mie scattering
    float3 sigmaT;   // total extinction
};

MediumSample SampleMedium(float altitude, float mieScale)
{
    const float h = max(altitude, 0.0f);
    const float densityR = exp(-h / kRayleighScaleHeight);
    const float densityM = exp(-h / kMieScaleHeight) * mieScale;
    const float densityO = max(0.0f, 1.0f - abs(h - kOzoneCenterAltitude) / kOzoneHalfWidth);

    MediumSample m;
    m.sigmaSR = kRayleighScattering * densityR;
    m.sigmaSM = kMieScattering * densityM;
    m.sigmaT = kRayleighScattering * densityR + kMieExtinction * densityM + kOzoneAbsorption * densityO;
    return m;
}

float RayleighPhase(float cosTheta)
{
    return 3.0f / (16.0f * kPi) * (1.0f + cosTheta * cosTheta);
}

// Cornette-Shanks, as in Bruneton 2017 / Hillaire 2020 and the CPU reference.
float MiePhase(float cosTheta)
{
    const float g2 = kMieG * kMieG;
    const float k = 3.0f / (8.0f * kPi) * (1.0f - g2) / (2.0f + g2);
    const float denom = 1.0f + g2 - 2.0f * kMieG * cosTheta;
    return k * (1.0f + cosTheta * cosTheta) / (denom * sqrt(denom));
}

// ---------------------------------------------------------------------------
// Transmittance LUT parameterisation (Bruneton 2017, section 4)
// ---------------------------------------------------------------------------

// uv -> (r, mu): r = distance from the planet centre, mu = cos of the zenith angle of the ray.
void TransmittanceUvToRMu(float2 uv, out float r, out float mu)
{
    const float h = sqrt(kTopRadius * kTopRadius - kBottomRadius * kBottomRadius);
    const float rho = h * uv.y;
    r = sqrt(rho * rho + kBottomRadius * kBottomRadius);
    const float dMin = kTopRadius - r;
    const float dMax = rho + h;
    const float d = dMin + uv.x * (dMax - dMin);
    mu = (d <= 0.0f) ? 1.0f : clamp((h * h - rho * rho - d * d) / (2.0f * r * d), -1.0f, 1.0f);
}

float2 TransmittanceRMuToUv(float r, float mu)
{
    const float h = sqrt(kTopRadius * kTopRadius - kBottomRadius * kBottomRadius);
    const float rho = sqrt(max(r * r - kBottomRadius * kBottomRadius, 0.0f));
    const float disc = r * r * (mu * mu - 1.0f) + kTopRadius * kTopRadius;
    const float d = max(0.0f, -r * mu + sqrt(max(disc, 0.0f)));
    const float dMin = kTopRadius - r;
    const float dMax = rho + h;
    return float2((d - dMin) / max(dMax - dMin, 1e-6f), rho / h);
}

// Transmittance from radius r along a ray with cosine mu to the top of the atmosphere.
float3 GetTransmittanceToTop(float r, float mu)
{
    const float rc = clamp(r, kBottomRadius, kTopRadius);
    const float2 uv = saturate(TransmittanceRMuToUv(rc, clamp(mu, -1.0f, 1.0f)));
    return g_transmittanceLut.SampleLevel(g_linearClamp, uv, 0.0f).rgb;
}

// 0 when the ray from radius r with cosine muLight towards the light hits the planet, else 1.
float PlanetShadow(float r, float muLight)
{
    const float rc = max(r, kBottomRadius);
    const float cosHorizon = -sqrt(max(0.0f, 1.0f - (kBottomRadius * kBottomRadius) / (rc * rc)));
    return (muLight < cosHorizon) ? 0.0f : 1.0f;
}

// Multiple-scattering function Psi_ms (Hillaire 2020, section 5.5) per unit light illuminance.
float3 GetMultiScattering(float r, float muLight)
{
    const float2 uv = float2(muLight * 0.5f + 0.5f, saturate((r - kBottomRadius) / (kTopRadius - kBottomRadius)));
    return g_multiScatLut.SampleLevel(g_linearClamp, saturate(uv), 0.0f).rgb;
}

// ---------------------------------------------------------------------------
// Sky-view LUT parameterisation (upper hemisphere, Hillaire 2020 section 5.3, non-linear in elevation)
// ---------------------------------------------------------------------------

float2 SkyViewDirToUv(float3 dir)
{
    const float u = atan2(dir.z, dir.x) / (2.0f * kPi) + 0.5f;
    const float v = sqrt(asin(saturate(dir.y)) / (0.5f * kPi));
    return float2(u, v);
}

float3 SkyViewUvToDir(float2 uv)
{
    const float elevation = uv.y * uv.y * 0.5f * kPi;
    const float phi = (uv.x - 0.5f) * 2.0f * kPi;
    const float c = cos(elevation);
    return float3(c * cos(phi), sin(elevation), c * sin(phi));
}

// ---------------------------------------------------------------------------
// Cubemap and sampling helpers (identical to SkyCubemapFromEquirect_CS.hlsl and RendererMathUtility.cpp)
// ---------------------------------------------------------------------------

// Cubemap texel center -> normalized direction. Face order: +X, -X, +Y, -Y, +Z, -Z.
float3 CubemapTexelDirection(uint face, uint x, uint y, uint faceSize)
{
    const float s = ((float(x) + 0.5f) / float(faceSize)) * 2.0f - 1.0f;
    const float t = ((float(y) + 0.5f) / float(faceSize)) * 2.0f - 1.0f;

    float3 dir;
    switch (face) {
    case 0:  dir = float3( 1.0f,   -t,   -s); break; // +X
    case 1:  dir = float3(-1.0f,   -t,    s); break; // -X
    case 2:  dir = float3(    s, 1.0f,    t); break; // +Y
    case 3:  dir = float3(    s,-1.0f,   -t); break; // -Y
    case 4:  dir = float3(    s,   -t, 1.0f); break; // +Z
    default: dir = float3(   -s,   -t,-1.0f); break; // -Z
    }
    return normalize(dir);
}

float2 Hammersley(uint i, uint n)
{
    const float radical = float(reversebits(i)) * 2.3283064365386963e-10f;
    return float2(float(i) / float(n), radical);
}

void BuildOrthonormalBasis(float3 n, out float3 t, out float3 b)
{
    const float3 up = (abs(n.y) < 0.999f) ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
    t = normalize(cross(up, n));
    b = cross(n, t);
}

float3 ToWorldFromLocal(float3 local, float3 n)
{
    float3 t;
    float3 b;
    BuildOrthonormalBasis(n, t, b);
    return normalize(t * local.x + b * local.y + n * local.z);
}

// GGX half-vector sample; alpha = roughness^2, as in the CPU ImportanceSampleGGX.
float3 ImportanceSampleGGX(float2 xi, float roughness, float3 n)
{
    const float a = roughness * roughness;
    const float phi = 2.0f * kPi * xi.x;
    const float cosTheta = sqrt((1.0f - xi.y) / (1.0f + (a * a - 1.0f) * xi.y));
    const float sinTheta = sqrt(max(0.0f, 1.0f - cosTheta * cosTheta));
    const float3 hLocal = float3(sinTheta * cos(phi), sinTheta * sin(phi), cosTheta);
    return ToWorldFromLocal(hLocal, n);
}

#endif
