//
// MolecularBodyExpand_CS.hlsl
// Particle character stage 2b-2 (GpuMolecularBodyStream): after MolecularBodyStep_CS, writes each
// particle as the 6 vertices of an octahedron into the vertex buffer of the particle scene mesh
// (ParticleCharacterSceneMesh: directions +x -x +y -y +z -z, normal = direction, uv 0). Colour is
// ParticleCharacterOverlay's BondColor / TextureBondColor in sRGB, converted to linear here.
//
// Bindings (inline root descriptors):
//   t0 : g_params     single ExpandParams element
//   t1 : g_colors     count uint, r | g<<8 | b<<16 sRGB (texture colour per sample)
//   u0 : g_particles  MolecularParticle array (48 bytes each), read only here
//   u1 : g_vertices   Vertex array (48 bytes each), particle i at 6 * i
// DXIL, so DX12 only for now.
//

struct ExpandParams
{
    uint  count;
    float radius;
    uint  textureColor;
    uint  pad;
};

struct MolecularParticle
{
    float3 position;
    float  bond;
    float3 velocity;
    float  delayHash;
    uint   released;
    uint   floorHits;
    uint2  pad;
};

struct Vertex
{
    float3 position;
    float3 normal;
    float4 color;
    float2 uv;
};

StructuredBuffer<ExpandParams> g_params : register(t0);
StructuredBuffer<uint> g_colors : register(t1);
RWStructuredBuffer<MolecularParticle> g_particles : register(u0);
RWStructuredBuffer<Vertex> g_vertices : register(u1);

static const float3 DIRECTIONS[6] = {
    float3(1.0f, 0.0f, 0.0f), float3(-1.0f, 0.0f, 0.0f),
    float3(0.0f, 1.0f, 0.0f), float3(0.0f, -1.0f, 0.0f),
    float3(0.0f, 0.0f, 1.0f), float3(0.0f, 0.0f, -1.0f),
};

float SrgbToLinear1(float c)
{
    return c <= 0.04045f ? c / 12.92f : pow((c + 0.055f) / 1.055f, 2.4f);
}

float3 SrgbToLinear(float3 c)
{
    return float3(SrgbToLinear1(c.x), SrgbToLinear1(c.y), SrgbToLinear1(c.z));
}

[numthreads(64, 1, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    const ExpandParams p = g_params[0];
    const uint i = dtid.x;
    if (i >= p.count)
    {
        return;
    }
    const MolecularParticle s = g_particles[i];
    const float b = saturate(s.bond);
    float3 srgb;
    if (p.textureColor != 0)
    {
        const uint packed = g_colors[i];
        const float3 tex = float3(packed & 0xFFu, (packed >> 8) & 0xFFu, (packed >> 16) & 0xFFu) / 255.0f;
        const float w = 0.5f * (1.0f - b);
        srgb = tex + (float3(0.35f, 0.55f, 1.0f) - tex) * w;
    }
    else
    {
        srgb = float3(0.35f + 0.65f * b, 0.55f + 0.15f * b, 1.0f - 0.75f * b);
    }
    const float4 color = float4(SrgbToLinear(srgb), 1.0f);

    for (uint k = 0; k < 6; ++k)
    {
        Vertex v;
        v.position = s.position + DIRECTIONS[k] * p.radius;
        v.normal = DIRECTIONS[k];
        v.color = color;
        v.uv = float2(0.0f, 0.0f);
        g_vertices[i * 6u + k] = v;
    }
}
