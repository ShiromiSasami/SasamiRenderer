// GPU splat of the gas-volume particles into the float4 cell grid (GpuParticleVolumeSplatter.cpp).
// Same cell range and kernel as ParticleSplatGrid::SplatSlab: k(s) = (1 - s^2)^3 (Zhu & Bridson 2005),
// summed as fixed point (x FIXED_SCALE) with InterlockedAdd (Gao et al. 2018, particle-to-grid step).
//   ClearCS -> zero the accumulators, SplatCS -> one thread per particle, PackCS -> float4 cells.

struct Particle
{
    float3 position;
    float radius;
    float weight;
    float attribute;
    uint channel;   // 0 smoke, 1 flame
    uint pad;
};

cbuffer SplatConstants : register(b0)
{
    float3 gOrigin;
    float gCellSize;
    uint3 gDims;
    uint gParticleCount;
    uint gCellCount;
    float gSmokeDensityCap;
    float gFixedScale;
    uint gPad;
};

StructuredBuffer<Particle> gParticles : register(t0);
RWStructuredBuffer<uint> gAccumulators : register(u0);   // per cell: smokeDensity, smokeAttr, flameDensity, flameAttr
RWStructuredBuffer<float4> gCells : register(u1);

// Dispatches wider than 65535 groups spill into Y (the host uses 65535 groups in X then).
static const uint MAX_GROUPS_X = 65535;

uint LinearIndex(uint3 groupId, uint3 threadId, uint threadsPerGroup)
{
    return (groupId.y * MAX_GROUPS_X + groupId.x) * threadsPerGroup + threadId.x;
}

[numthreads(256, 1, 1)]
void ClearCS(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    const uint cell = LinearIndex(groupId, threadId, 256);
    if (cell >= gCellCount)
    {
        return;
    }
    gAccumulators[cell * 4 + 0] = 0;
    gAccumulators[cell * 4 + 1] = 0;
    gAccumulators[cell * 4 + 2] = 0;
    gAccumulators[cell * 4 + 3] = 0;
}

[numthreads(64, 1, 1)]
void SplatCS(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    const uint index = LinearIndex(groupId, threadId, 64);
    if (index >= gParticleCount)
    {
        return;
    }

    const Particle p = gParticles[index];
    if (p.radius <= 0.0f || p.weight == 0.0f || gDims.x == 0 || gDims.y == 0 || gDims.z == 0)
    {
        return;
    }

    const float position[3] = { p.position.x, p.position.y, p.position.z };
    const float origin[3] = { gOrigin.x, gOrigin.y, gOrigin.z };
    const uint dims[3] = { gDims.x, gDims.y, gDims.z };
    uint lo[3];
    uint hi[3];
    [unroll]
    for (int a = 0; a < 3; ++a)
    {
        const float last = float(dims[a] - 1);
        float loF = ceil((position[a] - p.radius - origin[a]) / gCellSize - 0.5f);
        float hiF = floor((position[a] + p.radius - origin[a]) / gCellSize - 0.5f);
        loF = max(loF, 0.0f);
        hiF = min(hiF, last);
        if (loF > hiF)
        {
            return;
        }
        lo[a] = uint(loF);
        hi[a] = uint(hiF);
    }

    const uint baseChannel = (p.channel == 1) ? 2 : 0;
    const float invR2 = 1.0f / (p.radius * p.radius);
    for (uint z = lo[2]; z <= hi[2]; ++z)
    {
        const float dz = gOrigin.z + (float(z) + 0.5f) * gCellSize - p.position.z;
        for (uint y = lo[1]; y <= hi[1]; ++y)
        {
            const float dy = gOrigin.y + (float(y) + 0.5f) * gCellSize - p.position.y;
            for (uint x = lo[0]; x <= hi[0]; ++x)
            {
                const float dx = gOrigin.x + (float(x) + 0.5f) * gCellSize - p.position.x;
                const float s2 = (dx * dx + dy * dy + dz * dz) * invR2;
                if (s2 < 1.0f)
                {
                    const float t = 1.0f - s2;
                    const float w = p.weight * (t * t * t);
                    const uint cell = (z * gDims.y + y) * gDims.x + x;
                    const int density = int(round(w * gFixedScale));
                    const int weighted = int(round(w * p.attribute * gFixedScale));
                    uint previous;
                    if (density != 0)
                    {
                        InterlockedAdd(gAccumulators[cell * 4 + baseChannel], asuint(density), previous);
                    }
                    if (weighted != 0)
                    {
                        InterlockedAdd(gAccumulators[cell * 4 + baseChannel + 1], asuint(weighted), previous);
                    }
                }
            }
        }
    }
}

[numthreads(256, 1, 1)]
void PackCS(uint3 groupId : SV_GroupID, uint3 threadId : SV_GroupThreadID)
{
    const uint cell = LinearIndex(groupId, threadId, 256);
    if (cell >= gCellCount)
    {
        return;
    }

    const float invScale = 1.0f / gFixedScale;
    const float smokeDensity = float(asint(gAccumulators[cell * 4 + 0])) * invScale;
    const float smokeWeighted = float(asint(gAccumulators[cell * 4 + 1])) * invScale;
    const float flameDensity = float(asint(gAccumulators[cell * 4 + 2])) * invScale;
    const float flameWeighted = float(asint(gAccumulators[cell * 4 + 3])) * invScale;

    // Zero attribute where the density is zero, as ParticleSplatGrid::Attribute.
    const float smokeAttribute = smokeDensity > 0.0f ? smokeWeighted / smokeDensity : 0.0f;
    const float flameAttribute = flameDensity > 0.0f ? flameWeighted / flameDensity : 0.0f;

    // Soft cap cap * (1 - e^(-d / cap)), as the CPU pack loop in WindEffectsOverlay::BuildVolume.
    gCells[cell] = float4(gSmokeDensityCap * (1.0f - exp(-smokeDensity / gSmokeDensityCap)),
                          smokeAttribute, flameDensity, flameAttribute);
}
