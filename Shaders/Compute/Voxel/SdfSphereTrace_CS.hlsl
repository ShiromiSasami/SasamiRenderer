//
// SdfSphereTrace_CS.hlsl
// GPU twin of Voxel::RenderSdfTraceImage / TraceSdfRay (SdfSphereTracer.cpp): one thread per pixel
// sphere-traces (Hart 1996) the uploaded R32F SDF texture from a pinhole camera and writes the ray
// distance, the step count and the same Lambert-shaded BGRA8 colour. `voxel.sdf.trace check`
// compares it with the CPU tracer (GpuSdfSphereTracer).
//
// The trilinear sample uses Load and the CPU's clamp / floor / lerp order instead of a sampler, and
// every expression is `precise`, so + - * match the CPU. Division and sqrt are not correctly rounded
// on the GPU (D3D allows 2.5 ulp / 1 ulp), so the results are close but not guaranteed bit-identical.
//
// Bindings (one descriptor table per slot, see GpuSdfSphereTracer):
//   t0 : g_sdf     the uploaded SDF (voxel units, x + y*w + z*w*h)
//   t1 : g_params  single TraceParams element
//   u0 : g_output  width*height TraceResult, row-major, top row first
//

struct TraceParams
{
    float3 position;     float tanHalfFovY;
    float3 right;        float tanHalfFovX;
    float3 up;           float voxelSize;
    float3 forward;      float invVoxelSize;
    float3 gridOrigin;   float hitEpsilon;
    uint3  dim;          uint  maxSteps;
    uint   width;        uint  height;      float stepScale;  float minStep;
};

struct TraceResult
{
    float t;       // world units; -1 on a miss
    uint  steps;
    uint  bgra;    // B in the low byte (PngWriter order)
    uint  pad;
};

Texture3D<float> g_sdf : register(t0);
StructuredBuffer<TraceParams> g_params : register(t1);
RWStructuredBuffer<TraceResult> g_output : register(u0);

float SampleSdf(TraceParams p, float3 v)
{
    precise float3 u = float3(clamp(v.x - 0.5f, 0.0f, float(p.dim.x - 1)),
                              clamp(v.y - 0.5f, 0.0f, float(p.dim.y - 1)),
                              clamp(v.z - 0.5f, 0.0f, float(p.dim.z - 1)));
    precise float3 base = floor(u);
    const uint3 i0 = uint3(base);
    const uint3 i1 = min(i0 + 1, p.dim - 1);
    precise float3 f = u - base;
    const float c000 = g_sdf.Load(int4(i0.x, i0.y, i0.z, 0));
    const float c100 = g_sdf.Load(int4(i1.x, i0.y, i0.z, 0));
    const float c010 = g_sdf.Load(int4(i0.x, i1.y, i0.z, 0));
    const float c110 = g_sdf.Load(int4(i1.x, i1.y, i0.z, 0));
    const float c001 = g_sdf.Load(int4(i0.x, i0.y, i1.z, 0));
    const float c101 = g_sdf.Load(int4(i1.x, i0.y, i1.z, 0));
    const float c011 = g_sdf.Load(int4(i0.x, i1.y, i1.z, 0));
    const float c111 = g_sdf.Load(int4(i1.x, i1.y, i1.z, 0));
    precise float x00 = c000 + (c100 - c000) * f.x;
    precise float x10 = c010 + (c110 - c010) * f.x;
    precise float x01 = c001 + (c101 - c001) * f.x;
    precise float x11 = c011 + (c111 - c011) * f.x;
    precise float y0 = x00 + (x10 - x00) * f.y;
    precise float y1 = x01 + (x11 - x01) * f.y;
    precise float result = y0 + (y1 - y0) * f.z;
    return result;
}

float3 Normalize3(float3 v)
{
    precise float lengthSq = v.x * v.x + v.y * v.y + v.z * v.z;
    precise float len = sqrt(lengthSq);
    if (len > 0.0f)
    {
        precise float3 n = float3(v.x / len, v.y / len, v.z / len);
        return n;
    }
    return v;
}

// Slab test against [0, dim] in voxel space, as IntersectGridBox in SdfSphereTracer.cpp.
bool IntersectGridBox(TraceParams p, float3 o, float3 d, out float outNear, out float outFar)
{
    const float3 dims = float3(p.dim);
    precise float tNear = 0.0f;
    precise float tFar = 3.0e38f;
    outNear = 0.0f;
    outFar = 0.0f;
    [unroll]
    for (int axis = 0; axis < 3; ++axis)
    {
        if (abs(d[axis]) < 1.0e-12f)
        {
            if (o[axis] < 0.0f || o[axis] > dims[axis])
            {
                return false;
            }
            continue;
        }
        precise float inv = 1.0f / d[axis];
        precise float t0 = (0.0f - o[axis]) * inv;
        precise float t1 = (dims[axis] - o[axis]) * inv;
        if (t0 > t1)
        {
            const float swapped = t0;
            t0 = t1;
            t1 = swapped;
        }
        tNear = max(tNear, t0);
        tFar = min(tFar, t1);
        if (tNear > tFar)
        {
            return false;
        }
    }
    outNear = tNear;
    outFar = tFar;
    return true;
}

uint ToUnorm8(float value)
{
    precise float scaled = clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f;
    return uint(scaled);
}

[numthreads(8, 8, 1)]
void CSMain(uint3 dtid : SV_DispatchThreadID)
{
    const TraceParams p = g_params[0];
    if (dtid.x >= p.width || dtid.y >= p.height)
    {
        return;
    }
    const uint index = dtid.y * p.width + dtid.x;

    precise float ndcY = 1.0f - 2.0f * (float(dtid.y) + 0.5f) / float(p.height);
    precise float ndcX = 2.0f * (float(dtid.x) + 0.5f) / float(p.width) - 1.0f;
    precise float sx = ndcX * p.tanHalfFovX;
    precise float sy = ndcY * p.tanHalfFovY;
    precise float3 rayDir = float3(p.forward.x + p.right.x * sx + p.up.x * sy,
                                   p.forward.y + p.right.y * sx + p.up.y * sy,
                                   p.forward.z + p.right.z * sx + p.up.z * sy);
    const float3 dir = Normalize3(rayDir);
    precise float3 o = float3((p.position.x - p.gridOrigin.x) * p.invVoxelSize,
                              (p.position.y - p.gridOrigin.y) * p.invVoxelSize,
                              (p.position.z - p.gridOrigin.z) * p.invVoxelSize);

    TraceResult result;
    result.t = -1.0f;
    result.steps = 0;
    result.bgra = 60u | (30u << 8) | (20u << 16) | (255u << 24);   // miss colour of the CPU image
    result.pad = 0;

    float tNear = 0.0f;
    float tFar = 0.0f;
    bool hit = false;
    float3 normal = float3(0.0f, 0.0f, 0.0f);
    if (IntersectGridBox(p, o, dir, tNear, tFar))
    {
        precise float t = tNear;
        for (uint step = 0; step < p.maxSteps && t <= tFar; ++step)
        {
            precise float3 pos = float3(o.x + dir.x * t, o.y + dir.y * t, o.z + dir.z * t);
            const float d = SampleSdf(p, pos);
            result.steps = step + 1;
            if (d < p.hitEpsilon)
            {
                hit = true;
                precise float worldT = t * p.voxelSize;
                result.t = worldT;
                precise float3 g = float3(
                    SampleSdf(p, float3(pos.x + 1.0f, pos.y, pos.z)) - SampleSdf(p, float3(pos.x - 1.0f, pos.y, pos.z)),
                    SampleSdf(p, float3(pos.x, pos.y + 1.0f, pos.z)) - SampleSdf(p, float3(pos.x, pos.y - 1.0f, pos.z)),
                    SampleSdf(p, float3(pos.x, pos.y, pos.z + 1.0f)) - SampleSdf(p, float3(pos.x, pos.y, pos.z - 1.0f)));
                normal = Normalize3(g);
                break;
            }
            precise float advance = max(d * p.stepScale, p.minStep);
            t += advance;
        }
    }

    if (hit)
    {
        const float3 light = Normalize3(float3(0.4f, 0.8f, 0.3f));
        precise float lambert = max(0.0f, normal.x * light.x + normal.y * light.y + normal.z * light.z);
        precise float shade = 0.2f + 0.8f * lambert;
        precise float3 albedo = float3(0.55f + 0.35f * abs(normal.x),
                                       0.55f + 0.35f * abs(normal.y),
                                       0.55f + 0.35f * abs(normal.z));
        precise float b = albedo.z * shade;
        precise float gr = albedo.y * shade;
        precise float r = albedo.x * shade;
        result.bgra = ToUnorm8(b) | (ToUnorm8(gr) << 8) | (ToUnorm8(r) << 16) | (255u << 24);
    }
    g_output[index] = result;
}
