//
// FluidHeightfield_CS.hlsl
// GPU heightfield / shallow-water ripple simulation using the discrete 2D
// wave equation (Muller & Fischer, GDC 2008, "Fast Water Simulation for
// Games Using Height Fields"). One dispatch advances the (height, velocity)
// state by dt; ping-ponging between the read and write buffers is driven
// from C++.
//
// Bindings (root descriptors):
//   b0 : FluidUpdateCB   (root CBV)
//   t0 : g_readState     (current state, root SRV)
//   u0 : g_writeState    (next state,    root UAV)
//   b1 : WaterCurrentCB  (wind that drives the surface current, root CBV)
//   u1 : g_current       (per-cell current xz in m/s, root UAV, updated in place)
//
// Surface current (W-3): each cell relaxes toward scale * wind (about 3% of the wind,
// Keulegan 1951 / Wu 1983) with factor 1 - exp(-dt/tau), and the wave state is then
// carried along it by one semi-Lagrangian back-trace (Stam 1999) before the wave step.
// The current itself is not advected (it follows the local wind only).
//

cbuffer FluidUpdateCB : register(b0)
{
    float    g_originX;
    float    g_originZ;
    float    g_cellSize;
    float    g_invCellSizeSq;
    uint     g_countX;
    uint     g_countZ;
    float    g_waveSpeedSq;
    float    g_damping;
    float    g_dt;
    uint     g_splashActive;
    float    g_splashX;
    float    g_splashZ;
    float    g_splashRadius;
    float    g_splashStrength;
    float    g_surfaceHeight; // unused here; consumed by FluidSurface_VS
    float    g_pad1;
};

// Size must match DynamicWindSources::MAX_SOURCES; velocity.xyz already carries the envelope.
struct WindSource
{
    float4 positionRadius;
    float4 velocity;
};

cbuffer WaterCurrentCB : register(b1)
{
    uint       g_windCount;
    float      g_currentScale;   // 0 = current off (old path)
    float      g_currentRelax;
    uint       g_currentReset;
    float4     g_ambientWind;
    WindSource g_winds[8];
    float      g_pressureScale;    // gain / (rho_w g); 0 = no wind pressure (old path)
    float      g_gustCoefficient;
    float      g_windTime;
    float      g_windPad;
};

static const float AIR_DENSITY = 1.225f;
static const float GUST_CELL = 0.6f;     // metres per noise cell (cat's-paw size, by eye)
static const float GUST_PERIOD = 2.0f;   // flow-map cycle in seconds

StructuredBuffer<float2>   g_readState  : register(t0);
RWStructuredBuffer<float2> g_writeState : register(u0);
RWStructuredBuffer<float2> g_current    : register(u1);

float SampleHeight(uint2 coord, StructuredBuffer<float2> buf, uint countX, uint countZ)
{
    uint cx = min(coord.x, countX - 1);
    uint cz = min(coord.y, countZ - 1);
    return buf[cz * countX + cx].x;
}

float2 ReadStateClamped(int x, int z)
{
    const uint cx = (uint)clamp(x, 0, (int)g_countX - 1);
    const uint cz = (uint)clamp(z, 0, (int)g_countZ - 1);
    return g_readState[cz * g_countX + cx];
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

// (height, velocity) at a continuous cell position: bicubic Catmull-Rom, clamped to the min/max of
// the 2x2 cells around the point. Bilinear resampling every step smeared the ripples out within a
// second at 0.3 cells per step; the clamp keeps the cubic from overshooting (the limiter idea of
// Selle et al. 2008 / the monotone cubic of Fedkiw, Stam & Jensen 2001).
float2 SampleStateCubic(float2 cellPos)
{
    const float2 p = clamp(cellPos, float2(0.0f, 0.0f), float2(g_countX - 1, g_countZ - 1));
    const int2 i = (int2)floor(p);
    const float2 f = p - (float2)i;
    const float4 wx = CatmullRomWeights(f.x);
    const float4 wz = CatmullRomWeights(f.y);
    float2 result = float2(0.0f, 0.0f);
    [unroll] for (int dz = 0; dz < 4; ++dz)
    {
        float2 row = float2(0.0f, 0.0f);
        [unroll] for (int dx = 0; dx < 4; ++dx)
        {
            row += wx[dx] * ReadStateClamped(i.x + dx - 1, i.y + dz - 1);
        }
        result += wz[dz] * row;
    }
    const float2 s00 = ReadStateClamped(i.x, i.y);
    const float2 s10 = ReadStateClamped(i.x + 1, i.y);
    const float2 s01 = ReadStateClamped(i.x, i.y + 1);
    const float2 s11 = ReadStateClamped(i.x + 1, i.y + 1);
    return clamp(result, min(min(s00, s10), min(s01, s11)), max(max(s00, s10), max(s01, s11)));
}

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
    return wind;
}

float2 TargetCurrent(float3 worldPos)
{
    return g_currentScale * WindAt(worldPos).xz;
}

float GustHash(int2 p, int layer)
{
    uint h = (uint)p.x * 73856093u ^ (uint)p.y * 19349663u ^ (uint)layer * 83492791u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return (float)(h & 0xffffu) / 65535.0f * 2.0f - 1.0f;
}

// Smooth value noise in [-1, 1].
float GustNoise(float2 p, int layer)
{
    const int2 i = (int2)floor(p);
    const float2 f = p - floor(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    const float a = GustHash(i, layer);
    const float b = GustHash(i + int2(1, 0), layer);
    const float c = GustHash(i + int2(0, 1), layer);
    const float d = GustHash(i + int2(1, 1), layer);
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// Equivalent height of the air pressure on the surface at (x, z): pressure / (rho_w g) * gain.
// Stagnation pressure of wind blowing down onto the water plus turbulent pressure patches of the
// horizontal wind, carried downwind by a two-phase flow map (Vlachos 2010) so they drift with it.
float WindPressureHeight(float2 xz)
{
    const float3 w = WindAt(float3(xz.x, g_surfaceHeight, xz.y));
    const float down = max(-w.y, 0.0f);
    float pressure = 0.5f * AIR_DENSITY * down * down;
    const float speedSq = dot(w.xz, w.xz);
    if (g_gustCoefficient > 0.0f && speedSq > 1e-6f)
    {
        const float phase0 = frac(g_windTime / GUST_PERIOD);
        const float phase1 = frac(g_windTime / GUST_PERIOD + 0.5f);
        const float cycle = floor(g_windTime / GUST_PERIOD);
        const float n0 = GustNoise((xz - w.xz * phase0 * GUST_PERIOD) / GUST_CELL, (int)cycle * 2);
        const float n1 = GustNoise((xz - w.xz * phase1 * GUST_PERIOD) / GUST_CELL + 17.3f, (int)floor(g_windTime / GUST_PERIOD + 0.5f) * 2 + 1);
        const float blend = abs(1.0f - 2.0f * phase0); // weight of layer 1: 0 when phase0 = 0.5
        const float n = lerp(n0, n1, blend);
        pressure += g_gustCoefficient * AIR_DENSITY * speedSq * n;
    }
    return -g_pressureScale * pressure;
}

[numthreads(8, 8, 1)]
void CS_FluidUpdate(uint3 id : SV_DispatchThreadID)
{
    uint x = id.x;
    uint z = id.y;
    if (x >= g_countX || z >= g_countZ)
    {
        return;
    }

    uint idx = z * g_countX + x;

    float2 state    = g_readState[idx];
    float  height   = state.x;
    float  velocity = state.y;

    uint leftX  = (x == 0)              ? 0            : x - 1;
    uint rightX = (x + 1 >= g_countX)   ? g_countX - 1  : x + 1;
    uint upZ    = (z == 0)              ? 0            : z - 1;
    uint downZ  = (z + 1 >= g_countZ)   ? g_countZ - 1  : z + 1;

    float left  = SampleHeight(uint2(leftX, z), g_readState, g_countX, g_countZ);
    float right = SampleHeight(uint2(rightX, z), g_readState, g_countX, g_countZ);
    float up    = SampleHeight(uint2(x, upZ), g_readState, g_countX, g_countZ);
    float down  = SampleHeight(uint2(x, downZ), g_readState, g_countX, g_countZ);

    if (g_currentScale > 0.0f || g_currentReset != 0)
    {
        float2 current = (g_currentReset != 0) ? float2(0.0f, 0.0f) : g_current[idx];
        if (g_currentScale > 0.0f)
        {
            const float3 worldPos = float3(g_originX + x * g_cellSize, g_surfaceHeight, g_originZ + z * g_cellSize);
            current += (TargetCurrent(worldPos) - current) * g_currentRelax;
        }
        g_current[idx] = current;

        if (g_currentScale > 0.0f && any(current != 0.0f))
        {
            // Back-trace the whole 5-point stencil by the same offset, so the wave step below runs on
            // the advected field.
            const float2 back = float2(x, z) - current * g_dt / g_cellSize;
            const float2 centre = SampleStateCubic(back);
            height   = centre.x;
            velocity = centre.y;
            left  = SampleStateCubic(back + float2(-1.0f, 0.0f)).x;
            right = SampleStateCubic(back + float2(1.0f, 0.0f)).x;
            up    = SampleStateCubic(back + float2(0.0f, -1.0f)).x;
            down  = SampleStateCubic(back + float2(0.0f, 1.0f)).x;
        }
    }

    float sumNeighbors = left + right + up + down;
    float centre = height;

    // Wind pressure: the Laplacian sees h + p / (rho_w g), so the surface settles at -p / (rho_w g)
    // under steady pressure and moving pressure patches radiate ripples.
    if (g_pressureScale > 0.0f)
    {
        const float2 xz = float2(g_originX + x * g_cellSize, g_originZ + z * g_cellSize);
        centre += WindPressureHeight(xz);
        sumNeighbors += WindPressureHeight(xz + float2(-g_cellSize, 0.0f)) * (x > 0 ? 1.0f : 0.0f) +
                        WindPressureHeight(xz + float2(g_cellSize, 0.0f)) * (x + 1 < g_countX ? 1.0f : 0.0f) +
                        WindPressureHeight(xz + float2(0.0f, -g_cellSize)) * (z > 0 ? 1.0f : 0.0f) +
                        WindPressureHeight(xz + float2(0.0f, g_cellSize)) * (z + 1 < g_countZ ? 1.0f : 0.0f);
        // Clamped edges reuse the centre cell, as the height samples do.
        const float p0 = centre - height;
        sumNeighbors += p0 * ((x > 0 ? 0.0f : 1.0f) + (x + 1 < g_countX ? 0.0f : 1.0f) +
                              (z > 0 ? 0.0f : 1.0f) + (z + 1 < g_countZ ? 0.0f : 1.0f));
    }

    // Discrete 2D wave equation (Muller & Fischer, GDC 2008).
    float force = g_waveSpeedSq * (sumNeighbors - 4.0f * centre) * g_invCellSizeSq;
    velocity += force * g_dt;
    velocity *= g_damping;
    height += velocity * g_dt;

    if (g_splashActive != 0)
    {
        float worldX = g_originX + x * g_cellSize;
        float worldZ = g_originZ + z * g_cellSize;
        float dist   = length(float2(worldX - g_splashX, worldZ - g_splashZ));
        if (dist < g_splashRadius)
        {
            height += g_splashStrength * saturate(1.0f - dist / g_splashRadius);
        }
    }

    g_writeState[idx] = float2(height, velocity);
}
