//
// MolecularBodyChunk_CS.hlsl
// Particle character stage 2b-3b (GpuMolecularBodyStream): GPU twin of ShapeMatchingClusters::Solve +
// MolecularBody::PullTowardGoals (Mueller, Heidelberger, Teschner & Gross 2005 eq. 7; rotation by the
// iterative extraction of Mueller, Bender, Chentanez & Macklin 2016, warm-started per cluster), run
// after MolecularBodyStep_CS. One thread per cluster: every particle belongs to at most one cluster,
// so the thread moves its own members, x += (g - x) * stiffness * (1 - bond) and v += that / dt.
// Not written op by op (sin / cos / sqrt / division may differ from the CPU).
//
// Bindings (inline root descriptors):
//   t0 : g_params        single ChunkParams element
//   t1 : g_clusterStart  clusterCount + 1 offsets into g_members
//   t2 : g_members       particle indices, grouped by cluster
//   t3 : g_restOffset    3 floats per member: q_i = x0_i - c0
//   u0 : g_particles     MolecularParticle array (48 bytes each)
//   u1 : g_rotation      clusterCount quaternions (x, y, z, w), the warm start
// DXIL, so DX12 only for now.
//

struct ChunkParams
{
    uint  clusterCount;
    float stiffness;
    float dt;
    uint  resetRotation;   // 1 on the first solve after a capture: start from identity
    uint  pad0;
    uint  pad1;
    uint  pad2;
    uint  pad3;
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

StructuredBuffer<ChunkParams> g_params : register(t0);
StructuredBuffer<uint> g_clusterStart : register(t1);
StructuredBuffer<uint> g_members : register(t2);
StructuredBuffer<float> g_restOffset : register(t3);
RWStructuredBuffer<MolecularParticle> g_particles : register(u0);
RWStructuredBuffer<float4> g_rotation : register(u1);

static const uint EXTRACT_ITERATIONS = 10u;

// Row-major rotation, as QuaternionToMatrix: m[r] is row r.
float3x3 QuaternionToMatrix(float4 q)
{
    const float x = q.x, y = q.y, z = q.z, w = q.w;
    return float3x3(
        1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y - w * z),        2.0f * (x * z + w * y),
        2.0f * (x * y + w * z),        1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z - w * x),
        2.0f * (x * z - w * y),        2.0f * (y * z + w * x),        1.0f - 2.0f * (x * x + y * y));
}

float4 NormalizeQuaternion(float4 q)
{
    const float len = sqrt(dot(q, q));
    return len > 0.0f ? q / len : float4(0.0f, 0.0f, 0.0f, 1.0f);
}

// As ExtractRotation (ShapeMatchingClusters.cpp): columns of R(q) and of a.
float4 ExtractRotation(float3x3 a, float4 q)
{
    for (uint it = 0; it < EXTRACT_ITERATIONS; ++it)
    {
        const float3x3 r = QuaternionToMatrix(q);
        float3 omega = float3(0.0f, 0.0f, 0.0f);
        float dotSum = 0.0f;
        [unroll]
        for (int i = 0; i < 3; ++i)
        {
            const float3 rc = float3(r[0][i], r[1][i], r[2][i]);
            const float3 ac = float3(a[0][i], a[1][i], a[2][i]);
            omega += cross(rc, ac);
            dotSum += dot(rc, ac);
        }
        omega *= 1.0f / (abs(dotSum) + 1.0e-9f);
        const float angle = sqrt(dot(omega, omega));
        if (angle < 1.0e-9f)
        {
            break;
        }
        const float s = sin(0.5f * angle) / angle;
        const float4 d = float4(omega * s, cos(0.5f * angle));
        // q = d * q
        const float4 n = float4(
            d.w * q.x + d.x * q.w + d.y * q.z - d.z * q.y,
            d.w * q.y - d.x * q.z + d.y * q.w + d.z * q.x,
            d.w * q.z + d.x * q.y - d.y * q.x + d.z * q.w,
            d.w * q.w - d.x * q.x - d.y * q.y - d.z * q.z);
        q = NormalizeQuaternion(n);
    }
    return q;
}

[numthreads(64, 1, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    const ChunkParams cp = g_params[0];
    const uint k = dtid.x;
    if (k >= cp.clusterCount || !(cp.dt > 0.0f))
    {
        return;
    }
    const uint begin = g_clusterStart[k];
    const uint end = g_clusterStart[k + 1u];
    const float inv = 1.0f / (float)(end - begin);

    float3 c = float3(0.0f, 0.0f, 0.0f);
    for (uint m = begin; m < end; ++m)
    {
        c += g_particles[g_members[m]].position;
    }
    c *= inv;

    // A_pq = sum (x_i - c) q_i^T, row-major.
    float3x3 apq = (float3x3)0;
    for (uint m2 = begin; m2 < end; ++m2)
    {
        const float3 p = g_particles[g_members[m2]].position - c;
        const float3 q = float3(g_restOffset[m2 * 3u + 0u], g_restOffset[m2 * 3u + 1u], g_restOffset[m2 * 3u + 2u]);
        apq[0] += p.x * q;
        apq[1] += p.y * q;
        apq[2] += p.z * q;
    }

    const float4 start = cp.resetRotation != 0 ? float4(0.0f, 0.0f, 0.0f, 1.0f) : g_rotation[k];
    const float4 quat = ExtractRotation(apq, start);
    g_rotation[k] = quat;
    const float3x3 rot = QuaternionToMatrix(quat);

    const float invDt = 1.0f / cp.dt;
    for (uint m3 = begin; m3 < end; ++m3)
    {
        const uint i = g_members[m3];
        MolecularParticle s = g_particles[i];
        const float share = cp.stiffness * (1.0f - s.bond);
        if (!(share > 0.0f))
        {
            continue;
        }
        const float3 q = float3(g_restOffset[m3 * 3u + 0u], g_restOffset[m3 * 3u + 1u], g_restOffset[m3 * 3u + 2u]);
        const float3 g = mul(rot, q) + c;
        const float3 d = (g - s.position) * share;
        s.position += d;
        s.velocity += d * invDt;
        g_particles[i] = s;
    }
}
