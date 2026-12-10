// rhi.compute selftest: one HLSL compute shader that must give the same answer on every RHI
// backend. The SRVs and UAVs reuse register numbers (t0/t1 and u0/u1) on purpose, so a backend
// that binds descriptor-table slots by slot number instead of by register is caught.
// OpenGL runs the GLSL generated from this file (Compute/Generated/, see compute_glsl_gen.py).

struct RhiComputeSelfTestParams
{
    uint count;
    uint scale;
    uint pad0;
    uint pad1;
};

StructuredBuffer<RhiComputeSelfTestParams> g_params : register(t0);
StructuredBuffer<uint> g_input : register(t1);
RWStructuredBuffer<uint> g_output : register(u0);
RWStructuredBuffer<uint> g_sum : register(u1);

[numthreads(64, 1, 1)]
void CSMain(uint3 id : SV_DispatchThreadID)
{
    const RhiComputeSelfTestParams params = g_params[0];
    if (id.x >= params.count) {
        return;
    }
    const uint value = g_input[id.x] * params.scale + id.x;
    g_output[id.x] = value;
    uint previous;
    InterlockedAdd(g_sum[0], value, previous);
}
