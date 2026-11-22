//
// VirtualShadowPages_CS.hlsl
// Virtual shadow map page marking and physical page allocation (UE5 Virtual Shadow Maps,
// Lauritzen, SIGGRAPH 2021 "Shadows in UE5": a per-frame page table built from the depth buffer,
// stored like UE's PageTable as one uint per (level, page)). GPU twin of
// VirtualShadowPageMarker.cpp (MarkVisiblePages) and VirtualShadowPageTable::Allocate: every float
// op is spelled out in the same order and marked precise, and level selection uses the exact
// exponent helpers of VirtualShadowLevelMath.h, so the requested set matches the CPU.
//
// Bindings (inline root descriptors, see GpuVirtualShadowPageBuilder):
//   t0 : g_params     one VsmPageParams element
//   t1 : g_levels     per clipmap level: centre xyz, 0.5 / radius
//   t2 : g_depth      width * height reverse-Z depths, row 0 = top
//   u0 : g_flags      levelCount * 128 * 128 request flags (0/1), cleared by the caller
//   u1 : g_pageTable  physical page per entry or 0xFFFFFFFF
//   u2 : g_counters   [0] geometry pixels, [1] out-of-range pixels, [2] requested, [3] mapped
//

#define PAGE_SIZE 128u
#define PAGES_PER_AXIS 128u
#define PAGES_PER_LEVEL (PAGES_PER_AXIS * PAGES_PER_AXIS)
#define VIRTUAL_SIZE (PAGE_SIZE * PAGES_PER_AXIS)
#define UNMAPPED_PAGE 0xFFFFFFFFu
#define ALLOCATE_THREADS 1024u

struct VsmPageParams
{
    float4 invViewProjection[4];    // rows, camera clip -> world (row vectors)
    float4 cameraPosInvWidth;       // xyz camera position, w = 1 / width
    float4 rightInvHeight;          // xyz light right, w = 1 / height
    float4 upFootprintScaleSq;      // xyz light up, w = VirtualShadowClipmap::FootprintScaleSq()
    float4 forwardHalfInvDepthRange;// xyz light forward, w = 0.5 / depthRange
    uint width;
    uint height;
    uint levelCount;
    uint filterTexels;
    int firstLevel;
    int lastLevel;
    uint poolPageCount;
    uint pad0;
};

StructuredBuffer<VsmPageParams> g_params : register(t0);
StructuredBuffer<float4> g_levels : register(t1);
StructuredBuffer<float> g_depth : register(t2);
RWStructuredBuffer<uint> g_flags : register(u0);
RWStructuredBuffer<uint> g_pageTable : register(u1);
RWStructuredBuffer<uint> g_counters : register(u2);

int CeilLog2Exact(float x)
{
    const uint bits = asuint(x);
    const int exponent = int((bits >> 23) & 0xFFu) - 127;
    return (bits & 0x7FFFFFu) != 0u ? exponent + 1 : exponent;
}

int CeilHalf(int n)
{
    return n >= 0 ? (n + 1) / 2 : -((-n) / 2);
}

int CeilLog2OfSqrt(float squared)
{
    return CeilHalf(CeilLog2Exact(squared));
}

// VirtualShadowClipmap::SelectLevelFromSquaredDistance: level index or -1.
int SelectLevel(VsmPageParams p, float distanceSq)
{
    precise const float dSq = max(distanceSq, 1e-8f);
    precise const float footprintSq = dSq * p.upFootprintScaleSq.w;
    const int wanted = CeilLog2OfSqrt(footprintSq);
    const int minimum = CeilLog2OfSqrt(dSq);
    const int level = max(wanted, minimum);
    if (level > p.lastLevel)
    {
        return -1;
    }
    return max(level, p.firstLevel) - p.firstLevel;
}

[numthreads(8, 8, 1)]
void CSMark(uint3 dtid : SV_DispatchThreadID)
{
    const VsmPageParams p = g_params[0];
    const uint x = dtid.x;
    const uint y = dtid.y;
    if (x >= p.width || y >= p.height)
    {
        return;
    }
    const float depth = g_depth[y * p.width + x];
    if (depth <= 0.0f)
    {
        return;
    }
    InterlockedAdd(g_counters[0], 1u);

    // ReconstructMarkingPixel
    precise const float fx = float(x) + 0.5f;
    precise const float fy = float(y) + 0.5f;
    precise const float ndcX = fx * p.cameraPosInvWidth.w * 2.0f - 1.0f;
    precise const float ndcY = 1.0f - fy * p.rightInvHeight.w * 2.0f;
    precise float4 h = ndcX * p.invViewProjection[0];
    h = h + ndcY * p.invViewProjection[1];
    h = h + depth * p.invViewProjection[2];
    h = h + p.invViewProjection[3];
    if (abs(h.w) < 1e-20f)
    {
        InterlockedAdd(g_counters[1], 1u);
        return;
    }
    precise const float3 world = h.xyz / h.w;
    precise const float3 d = world - p.cameraPosInvWidth.xyz;
    precise float distanceSq = d.x * d.x;
    distanceSq = distanceSq + d.y * d.y;
    distanceSq = distanceSq + d.z * d.z;

    const int level = SelectLevel(p, distanceSq);
    if (level < 0)
    {
        InterlockedAdd(g_counters[1], 1u);
        return;
    }

    // VirtualShadowClipmap::Project
    const float4 levelData = g_levels[level];
    precise const float3 rel = world - levelData.xyz;
    precise float dotRight = rel.x * p.rightInvHeight.x;
    dotRight = dotRight + rel.y * p.rightInvHeight.y;
    dotRight = dotRight + rel.z * p.rightInvHeight.z;
    precise float dotUp = rel.x * p.upFootprintScaleSq.x;
    dotUp = dotUp + rel.y * p.upFootprintScaleSq.y;
    dotUp = dotUp + rel.z * p.upFootprintScaleSq.z;
    precise float dotForward = rel.x * p.forwardHalfInvDepthRange.x;
    dotForward = dotForward + rel.y * p.forwardHalfInvDepthRange.y;
    dotForward = dotForward + rel.z * p.forwardHalfInvDepthRange.z;
    precise const float u = dotRight * levelData.w + 0.5f;
    precise const float v = 0.5f - dotUp * levelData.w;
    precise const float lightDepth = 0.5f - dotForward * p.forwardHalfInvDepthRange.w;
    const bool valid = u >= 0.0f && u < 1.0f && v >= 0.0f && v < 1.0f && lightDepth >= 0.0f && lightDepth <= 1.0f;
    if (!valid)
    {
        InterlockedAdd(g_counters[1], 1u);
        return;
    }
    precise const float texelX = u * float(VIRTUAL_SIZE);
    precise const float texelY = v * float(VIRTUAL_SIZE);
    const float filter = float(p.filterTexels);
    const float maxTexel = float(VIRTUAL_SIZE - 1u);
    precise const float loX = texelX - filter;
    precise const float hiX = texelX + filter;
    precise const float loY = texelY - filter;
    precise const float hiY = texelY + filter;
    const uint x0 = uint(max(loX, 0.0f)) / PAGE_SIZE;
    const uint x1 = uint(min(hiX, maxTexel)) / PAGE_SIZE;
    const uint y0 = uint(max(loY, 0.0f)) / PAGE_SIZE;
    const uint y1 = uint(min(hiY, maxTexel)) / PAGE_SIZE;
    const uint levelBase = uint(level) * PAGES_PER_LEVEL;
    for (uint py = y0; py <= y1; ++py)
    {
        for (uint px = x0; px <= x1; ++px)
        {
            g_flags[levelBase + py * PAGES_PER_AXIS + px] = 1u;
        }
    }
}

groupshared uint gs_scan[ALLOCATE_THREADS];

// VirtualShadowPageTable::Allocate: requested entries get physical pages in index order
// (levels fine to coarse, pages in raster order) until the pool is full. One group: each thread
// owns a contiguous chunk, a Hillis-Steele scan of the chunk counts gives its first page.
[numthreads(ALLOCATE_THREADS, 1, 1)]
void CSAllocate(uint3 gtid : SV_GroupThreadID)
{
    const VsmPageParams p = g_params[0];
    const uint t = gtid.x;
    const uint entryCount = p.levelCount * PAGES_PER_LEVEL;
    const uint chunk = (entryCount + ALLOCATE_THREADS - 1u) / ALLOCATE_THREADS;
    const uint begin = min(t * chunk, entryCount);
    const uint end = min(begin + chunk, entryCount);

    uint count = 0u;
    for (uint i = begin; i < end; ++i)
    {
        count += g_flags[i] != 0u ? 1u : 0u;
    }
    gs_scan[t] = count;
    GroupMemoryBarrierWithGroupSync();
    for (uint offset = 1u; offset < ALLOCATE_THREADS; offset <<= 1u)
    {
        const uint add = t >= offset ? gs_scan[t - offset] : 0u;
        GroupMemoryBarrierWithGroupSync();
        gs_scan[t] += add;
        GroupMemoryBarrierWithGroupSync();
    }

    uint next = gs_scan[t] - count;
    for (uint j = begin; j < end; ++j)
    {
        uint physical = UNMAPPED_PAGE;
        if (g_flags[j] != 0u)
        {
            physical = next < p.poolPageCount ? next : UNMAPPED_PAGE;
            ++next;
        }
        g_pageTable[j] = physical;
    }
    if (t == ALLOCATE_THREADS - 1u)
    {
        const uint total = gs_scan[t];
        g_counters[2] = total;
        g_counters[3] = min(total, p.poolPageCount);
    }
}
