//
// WindParticleStep_CS.hlsl
// GPU twin of StepWindParticle (WindDrivenParticles.cpp): one thread per particle, drag toward the
// steady projected wind, buoyancy/flutter, spin, wall push-out. The SDF and the staggered velocity are
// sampled exactly like ProjectedWindField (SampleSdfTrilinear, StaggeredVelocityGrid::Sample).
// To stay comparable with the CPU every intermediate is `precise` and written one operation per
// statement in the CPU's evaluation order, so the compiler cannot fuse anything into mad/fma.
// sin, sqrt and division may still differ from the CPU by an ulp.
// 6c-7: with useGusts the gust noise of GustedWindField is added inside the grid (WindGustNoise.hlsli,
// not op by op).
// Run-time wind sources (DynamicWindSources) come packed in StepParams: inside the grid when
// sourcesInside, outside it when keepOutside (stream window: outside particles live on in outsideWind).
//
// Bindings (one descriptor table per slot, see GpuWindParticleStepper):
//   t0 : g_sdf        signed distance in voxel units, dimX*dimY*dimZ, x fastest
//   t1 : g_u          (dimX+1)*dimY*dimZ
//   t2 : g_v          dimX*(dimY+1)*dimZ
//   t3 : g_w          dimX*dimY*(dimZ+1)
//   t4 : g_params     single StepParams element
//   u0 : g_particles  WindParticle array (64 bytes each)
//

struct WindParticle
{
    float3 position;
    float  age;
    float3 velocity;
    float  lifetime;
    float  angle;
    float  spin;
    float  phase;
    uint   alive;
    float  flutterAxisX;
    float  flutterAxisZ;
    uint   wallHits;
    uint   pad;
};

#include "Compute/Voxel/WindGustParams.hlsli"

// DynamicWindSourceGpu; the array size must match DynamicWindSources::MAX_SOURCES. velocity.xyz
// already carries the source envelope.
struct WindSource
{
    float4 positionRadius;
    float4 velocity;
};

struct StepParams
{
    float3 origin;
    float  voxelSize;
    float  invVoxelSize;
    uint   dimX;
    uint   dimY;
    uint   dimZ;
    float  dt;
    float  tau;
    float  decay;
    float  buoyancy;
    float3 acceleration;
    float  flutterAcceleration;
    float  flutterFrequency;
    float  wallFriction;
    uint   flutter;
    uint   particleCount;
    uint   useGusts;          // 6c-7: 1 = add the gust noise (WindGustNoise.hlsli) inside the field
    WindGustParams gust;
    uint   gustPad0;
    uint   gustPad1;
    uint   gustPad2;
    uint   keepOutside;       // 1 = outside the grid: no escape, wind = outsideWind (+ sources)
    float3 outsideWind;
    uint   sourcesInside;     // 1 = add the sources inside the grid too
    uint   sourceCount;
    uint   sourcePad0;
    uint   sourcePad1;
    WindSource sources[8];
};

#ifdef WIND_FIELD_NANOVDB
// WindParticleStepNano_CS.hlsl: t0-t3 hold NanoVDB float grids (WindFieldSampling.hlsli).
StructuredBuffer<uint> g_sdf : register(t0);
StructuredBuffer<uint> g_u : register(t1);
StructuredBuffer<uint> g_v : register(t2);
StructuredBuffer<uint> g_w : register(t3);
#else
StructuredBuffer<float> g_sdf : register(t0);
StructuredBuffer<float> g_u : register(t1);
StructuredBuffer<float> g_v : register(t2);
StructuredBuffer<float> g_w : register(t3);
#endif
StructuredBuffer<StepParams> g_params : register(t4);
RWStructuredBuffer<WindParticle> g_particles : register(u0);

static const float TWO_PI = 6.28318530717958647692f;
static const float PUSH_OUT_VOXELS = 0.05f;

#include "Compute/Voxel/WindFieldSampling.hlsli"
#include "Compute/Voxel/WindGustNoise.hlsli"

WindFieldGrid FieldGrid(StepParams sp)
{
    WindFieldGrid g;
    g.origin = sp.origin;
    g.voxelSize = sp.voxelSize;
    g.invVoxelSize = sp.invVoxelSize;
    g.dimX = sp.dimX;
    g.dimY = sp.dimY;
    g.dimZ = sp.dimZ;
    return g;
}

bool Contains(StepParams sp, float3 p)
{
    return WindFieldContains(FieldGrid(sp), p);
}

float Distance(StepParams sp, float3 p)
{
    return WindFieldDistance(FieldGrid(sp), p);
}

float3 Velocity(StepParams sp, float3 p)
{
    return WindFieldVelocity(FieldGrid(sp), p);
}

[numthreads(64, 1, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    const StepParams sp = g_params[0];
    const uint index = dtid.x;
    if (index >= sp.particleCount)
    {
        return;
    }
    WindParticle s = g_particles[index];
    if (s.alive == 0)
    {
        return;
    }

    precise float3 p = s.position;
    precise float3 v = s.velocity;

    precise float3 u = float3(0.0f, 0.0f, 0.0f);
    const bool inside = Contains(sp, p);
    if (inside)
    {
        u = Velocity(sp, p);
        if (sp.useGusts != 0)
        {
            // GustedWindField::Velocity: base + gusts. The gust part is not written op by op.
            precise float3 gust = GustVelocity(FieldGrid(sp), sp.gust, p);
            u.x = u.x + gust.x;
            u.y = u.y + gust.y;
            u.z = u.z + gust.z;
        }
    }
    else if (sp.keepOutside != 0)
    {
        u = sp.outsideWind;
    }
    if (inside ? sp.sourcesInside != 0 : sp.keepOutside != 0)
    {
        // DynamicWindSources::Sample in the CPU's order (StepWindParticle).
        for (uint i = 0; i < sp.sourceCount; ++i)
        {
            precise float dx = p.x - sp.sources[i].positionRadius.x;
            precise float dy = p.y - sp.sources[i].positionRadius.y;
            precise float dz = p.z - sp.sources[i].positionRadius.z;
            precise float dx2 = dx * dx;
            precise float dy2 = dy * dy;
            precise float dz2 = dz * dz;
            precise float d2 = dx2 + dy2;
            d2 = d2 + dz2;
            precise float r = sp.sources[i].positionRadius.w;
            precise float r2 = r * r;
            precise float q = d2 / r2;
            precise float oneMinusQ = 1.0f - q;
            precise float w = (r > 0.0f && q < 1.0f) ? oneMinusQ * oneMinusQ : 0.0f;
            [unroll]
            for (int k = 0; k < 3; ++k)
            {
                precise float add = w * sp.sources[i].velocity[k];
                u[k] = u[k] + add;
            }
        }
    }

    precise float ratio = s.age / s.lifetime;
    precise float ratioLow = max(ratio, 0.0f);
    precise float age01 = min(ratioLow, 1.0f);
    precise float oneMinusAge = 1.0f - age01;
    precise float buoy = sp.buoyancy * oneMinusAge;
    precise float3 a;
    a.x = sp.acceleration.x;
    a.y = sp.acceleration.y + buoy;
    a.z = sp.acceleration.z;
    if (sp.flutter != 0)
    {
        precise float phaseRate = TWO_PI * sp.flutterFrequency;
        phaseRate = phaseRate * sp.dt;
        s.phase = s.phase + phaseRate;
        precise float sinPhase = sin(s.phase);
        precise float side = sp.flutterAcceleration * sinPhase;
        precise float sx = s.flutterAxisX * side;
        precise float sy = 0.0f * side;
        precise float sz = s.flutterAxisZ * side;
        a.x = a.x + sx;
        a.y = a.y + sy;
        a.z = a.z + sz;
    }
    precise float spinStep = s.spin * sp.dt;
    s.angle = s.angle + spinStep;

    precise float oneMinusDecay = 1.0f - sp.decay;
    [unroll]
    for (int c = 0; c < 3; ++c)
    {
        precise float aTau = a[c] * sp.tau;
        precise float target = u[c] + aTau;
        precise float offset = v[c] - target;
        precise float t1 = target * sp.dt;
        precise float t2 = offset * sp.tau;
        t2 = t2 * oneMinusDecay;
        precise float t3 = t1 + t2;
        p[c] = p[c] + t3;
        precise float t4 = offset * sp.decay;
        v[c] = target + t4;
    }
    s.age = s.age + sp.dt;

    precise float d = Distance(sp, p);
    if (d < 0.0f)
    {
        s.wallHits = s.wallHits + 1u;
        precise float h = 0.5f * sp.voxelSize;
        precise float3 n;
        [unroll]
        for (int k = 0; k < 3; ++k)
        {
            precise float3 hi = p;
            precise float3 lo = p;
            hi[k] = hi[k] + h;
            lo[k] = lo[k] - h;
            precise float dHi = Distance(sp, hi);
            precise float dLo = Distance(sp, lo);
            n[k] = dHi - dLo;
        }
        precise float nx2 = n.x * n.x;
        precise float ny2 = n.y * n.y;
        precise float nz2 = n.z * n.z;
        precise float sum = nx2 + ny2;
        sum = sum + nz2;
        precise float len = sqrt(sum);
        if (len < 1e-6f)
        {
            n = float3(0.0f, 1.0f, 0.0f);
        }
        else
        {
            n.x = n.x / len;
            n.y = n.y / len;
            n.z = n.z / len;
        }
        precise float negD = -d;
        precise float pushBias = PUSH_OUT_VOXELS * sp.voxelSize;
        precise float push = negD + pushBias;
        [unroll]
        for (int m = 0; m < 3; ++m)
        {
            precise float move = n[m] * push;
            p[m] = p[m] + move;
        }
        precise float vnx = v.x * n.x;
        precise float vny = v.y * n.y;
        precise float vnz = v.z * n.z;
        precise float vn = vnx + vny;
        vn = vn + vnz;
        if (vn < 0.0f)
        {
            [unroll]
            for (int q = 0; q < 3; ++q)
            {
                precise float remove = vn * n[q];
                v[q] = v[q] - remove;
            }
        }
        [unroll]
        for (int r = 0; r < 3; ++r)
        {
            v[r] = v[r] * sp.wallFriction;
        }
    }

    if (s.age >= s.lifetime)
    {
        s.alive = 0;
    }
    else if (sp.keepOutside == 0 && !Contains(sp, p))
    {
        s.alive = 0;
    }

    s.position = p;
    s.velocity = v;
    g_particles[index] = s;
}
