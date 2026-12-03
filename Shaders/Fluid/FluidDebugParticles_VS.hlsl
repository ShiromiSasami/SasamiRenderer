//
// FluidDebugParticles_VS.hlsl
// Debug view of the heightfield water: one instanced unit sphere per simulation cell, placed at
// the cell centre on the simulated surface and coloured by the cell's vertical velocity or height.
// Reads the same state buffer FluidSurface_VS reads (written by FluidHeightfield_CS).
//
// Bindings (root descriptors):
//   b0 : CameraCB          (root CBV, ALL)    extra0 = (radius m, velocity range, height range, mode)
//                                             extra1.x = height exaggeration
//   b1 : FluidGridInfoCB   (root CBV, ALL)    subset view of FluidUpdateCBData
//   t0 : g_heightState     (root SRV, VERTEX) (height, vertical velocity) per cell, z * countX + x
//

cbuffer CameraCB : register(b0)
{
    row_major float4x4 viewProj;
    row_major float4x4 world;
    float4             extra0;
    float4             extra1;
    float4             extra2;
};

// Mirrors FluidHeightfieldSim::FluidUpdateCBData byte-for-byte (same as FluidSurface_VS).
cbuffer FluidGridInfoCB : register(b1)
{
    float    originX;
    float    originZ;
    float    cellSize;
    float    invCellSizeSq;
    uint     countX;
    uint     countZ;
    float    waveSpeedSq;
    float    damping;
    float    dt;
    uint     splashActive;
    float    splashX;
    float    splashZ;
    float    splashRadius;
    float    splashStrength;
    float    surfaceHeight;
    float    pad1;
};

StructuredBuffer<float2> g_heightState : register(t0);

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    uint   instance : SV_InstanceID;
};

struct PSInput
{
    float4 svPosition  : SV_POSITION;
    float3 worldNormal : TEXCOORD0;
    float3 color       : TEXCOORD1;
};

// Signed value / range clamped to [-1, 1]: blue at -1, white at 0, red at +1.
float3 DivergingColor(float value, float range)
{
    float t = clamp(value / max(range, 1e-6f), -1.0f, 1.0f);
    float3 white = float3(1.0f, 1.0f, 1.0f);
    float3 red   = float3(0.9f, 0.1f, 0.05f);
    float3 blue  = float3(0.05f, 0.2f, 0.95f);
    return t >= 0.0f ? lerp(white, red, t) : lerp(white, blue, -t);
}

PSInput VSMain(VSInput input)
{
    uint x = input.instance % countX;
    // The instance count is the sim's current cell count, b1 is the one its last Update wrote: clamp
    // like FluidSurface_VS so a grid size change before the buffers are reallocated stays in range.
    uint z = min(input.instance / countX, countZ - 1u);
    float2 state = g_heightState[z * countX + x];

    float radius      = extra0.x;
    float heightScale = extra1.x;
    float3 centre = float3(originX + (float)x * cellSize,
                           surfaceHeight + state.x * heightScale,
                           originZ + (float)z * cellSize);
    float3 worldPos = input.position * radius + centre;

    bool heightMode = extra0.w > 0.5f;
    float value = heightMode ? state.x : state.y;
    float range = heightMode ? extra0.z : extra0.y;

    PSInput o;
    o.svPosition  = mul(float4(worldPos, 1.0f), viewProj);
    o.worldNormal = input.normal;
    o.color       = DivergingColor(value, range);
    return o;
}
