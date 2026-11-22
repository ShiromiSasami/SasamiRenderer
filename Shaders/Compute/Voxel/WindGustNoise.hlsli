//
// WindGustNoise.hlsli
// GPU twin of the gust part of GustedWindField (2b-3a-3): Voxel::SdfWindField with laminar = false,
// i.e. curl of a ramped, downwind-scrolling gradient-noise potential (Bridson, Hourihan & Nordenstam
// 2007, eq. 4-5), central differences of half a voxel, speed clamped to maxSpeedScale * |wind|.
// Same hash (murmur3 finalizer), Perlin's 12 gradients, quintic fade and SDF normal as SdfWindField.cpp.
// Not written op by op: exp-free, but sqrt / division / fade may differ from the CPU by a few ulp.
// Needs WindFieldSampling.hlsli (WindFieldGrid, WindFieldDistance) included first.
//

struct WindGustParams
{
    float3 wind;            // m/s, scroll direction and amplitude reference
    float  rampWidth;       // m
    float  turbulence;
    float  noiseScale;      // m
    float  time;            // s
    float  maxSpeedScale;
};

uint GustHashLattice(int ix, int iy, int iz, uint channel)
{
    uint h = channel * 0x9e3779b9u;
    h ^= (uint)ix * 0x85ebca6bu;
    h = (h << 13) | (h >> 19);
    h ^= (uint)iy * 0xc2b2ae35u;
    h = (h << 13) | (h >> 19);
    h ^= (uint)iz * 0x27d4eb2fu;
    h ^= h >> 16;
    h *= 0x85ebca6bu;
    h ^= h >> 13;
    h *= 0xc2b2ae35u;
    h ^= h >> 16;
    return h;
}

float GustGradientDot(uint hash, float x, float y, float z)
{
    switch (hash % 12u)
    {
    case 0: return x + y;
    case 1: return -x + y;
    case 2: return x - y;
    case 3: return -x - y;
    case 4: return x + z;
    case 5: return -x + z;
    case 6: return x - z;
    case 7: return -x - z;
    case 8: return y + z;
    case 9: return -y + z;
    case 10: return y - z;
    default: return -y - z;
    }
}

float GustFade(float t)
{
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

float GustLerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

float GustGradientNoise(float3 p, uint channel)
{
    const float3 f = floor(p);
    const int ix = (int)f.x;
    const int iy = (int)f.y;
    const int iz = (int)f.z;
    const float3 t = p - f;
    const float u = GustFade(t.x);
    const float v = GustFade(t.y);
    const float w = GustFade(t.z);
    float corner[8];
    [unroll]
    for (int i = 0; i < 8; ++i)
    {
        const int dx = i & 1;
        const int dy = (i >> 1) & 1;
        const int dz = (i >> 2) & 1;
        corner[i] = GustGradientDot(GustHashLattice(ix + dx, iy + dy, iz + dz, channel),
                                    t.x - (float)dx, t.y - (float)dy, t.z - (float)dz);
    }
    const float x00 = GustLerp(corner[0], corner[1], u);
    const float x10 = GustLerp(corner[2], corner[3], u);
    const float x01 = GustLerp(corner[4], corner[5], u);
    const float x11 = GustLerp(corner[6], corner[7], u);
    return GustLerp(GustLerp(x00, x10, v), GustLerp(x01, x11, v), w);
}

float GustRamp(float r)
{
    if (r >= 1.0f)
    {
        return 1.0f;
    }
    if (r <= -1.0f)
    {
        return -1.0f;
    }
    const float r2 = r * r;
    return r * (15.0f / 8.0f - 10.0f / 8.0f * r2 + 3.0f / 8.0f * r2 * r2);
}

float3 GustSdfNormal(WindFieldGrid grid, float3 p)
{
    const float h = 0.5f * grid.voxelSize;
    float3 n;
    n.x = WindFieldDistance(grid, p + float3(h, 0.0f, 0.0f)) - WindFieldDistance(grid, p - float3(h, 0.0f, 0.0f));
    n.y = WindFieldDistance(grid, p + float3(0.0f, h, 0.0f)) - WindFieldDistance(grid, p - float3(0.0f, h, 0.0f));
    n.z = WindFieldDistance(grid, p + float3(0.0f, 0.0f, h)) - WindFieldDistance(grid, p - float3(0.0f, 0.0f, h));
    const float len = sqrt(dot(n, n));
    if (len < 1.0e-6f)
    {
        return float3(0.0f, 0.0f, 0.0f);
    }
    return n * (1.0f / len);
}

// SdfWindField::PotentialWithGauge with laminar = false (the gauge does not enter).
float3 GustPotential(WindFieldGrid grid, WindGustParams gp, float3 p)
{
    float3 psi = float3(0.0f, 0.0f, 0.0f);
    if (gp.turbulence != 0.0f && gp.noiseScale > 0.0f)
    {
        const float windLength = sqrt(dot(gp.wind, gp.wind));
        const float invScale = 1.0f / gp.noiseScale;
        const float3 q = (p - gp.time * gp.wind) * invScale;
        const float amplitude = gp.turbulence * windLength * gp.noiseScale;
        psi = amplitude * float3(GustGradientNoise(q, 0u), GustGradientNoise(q, 1u), GustGradientNoise(q, 2u));
    }
    float blend = 1.0f;
    if (gp.rampWidth > 0.0f)
    {
        blend = abs(GustRamp(WindFieldDistance(grid, p) / gp.rampWidth));
    }
    if (blend >= 1.0f)
    {
        return psi;
    }
    const float3 n = GustSdfNormal(grid, p);
    const float nDotPsi = dot(n, psi);
    return blend * psi + (1.0f - blend) * n * nDotPsi;
}

// SdfWindField::Velocity with laminar = false.
float3 GustVelocity(WindFieldGrid grid, WindGustParams gp, float3 p)
{
    const float h = 0.5f * grid.voxelSize;
    const float inv2h = 1.0f / (2.0f * h);
    const float3 dx = (GustPotential(grid, gp, p + float3(h, 0.0f, 0.0f)) - GustPotential(grid, gp, p - float3(h, 0.0f, 0.0f))) * inv2h;
    const float3 dy = (GustPotential(grid, gp, p + float3(0.0f, h, 0.0f)) - GustPotential(grid, gp, p - float3(0.0f, h, 0.0f))) * inv2h;
    const float3 dz = (GustPotential(grid, gp, p + float3(0.0f, 0.0f, h)) - GustPotential(grid, gp, p - float3(0.0f, 0.0f, h))) * inv2h;
    float3 v = float3(dy.z - dz.y, dz.x - dx.z, dx.y - dy.x);
    const float windLength = sqrt(dot(gp.wind, gp.wind));
    if (windLength > 0.0f && gp.maxSpeedScale > 0.0f)
    {
        const float maxSpeed = gp.maxSpeedScale * windLength;
        const float speed = sqrt(dot(v, v));
        if (speed > maxSpeed)
        {
            v = v * (maxSpeed / speed);
        }
    }
    return v;
}
