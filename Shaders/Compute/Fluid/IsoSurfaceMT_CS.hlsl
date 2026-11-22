//
// IsoSurfaceMT_CS.hlsl
// GPU marching tetrahedra over a smoke density field. Mirrors the CPU ExtractIsoSurface in
// Source/Renderer/Fluid/MarchingTetrahedra.cpp (Kuhn split into 6 tetrahedra, edge vertices by linear
// interpolation, normals from the interpolated central-difference gradient, counter-clockwise winding seen from
// outside), except that vertices are not shared: every triangle appends its 3 vertices with an atomic counter
// (InterlockedAdd) and triangles past the capacity are dropped (the counter keeps counting).
// CSReset (1 thread) zeroes the args, CSExtract (one thread per cube of the padded lattice, cube bases -1..dims-1
// per axis) appends triangles, CSFinalize (1 thread) writes the DrawIndexed arguments.
//
// Bindings (inline root descriptors, see GpuIsoSurfaceExtractor):
//   t0 : g_params    single IsoParams element
//   t1 : g_density   float4 per cell (w = density), cell (x, y, z) at x + y * dims.x + z * dims.x * dims.y
//   u0 : g_vertices  raw, Vertex records of 48 bytes {float3 position, float3 normal, float4 color, float2 uv}
//   u1 : g_args      raw, 32 bytes: [0, 20) DrawIndexed arguments, [20, 24) triangle counter
//

#define VERTEX_STRIDE 48
#define COUNTER_OFFSET 20
#define MIN_NORMAL_LENGTH 1e-20

struct IsoParams
{
    uint3  dims;
    uint   maxTriangles;
    float3 origin;
    float  cellSize;
    float  iso;
    float3 pad;
};

StructuredBuffer<IsoParams> g_params : register(t0);
StructuredBuffer<float4> g_density : register(t1);
RWByteAddressBuffer g_vertices : register(u0);
RWByteAddressBuffer g_args : register(u1);

// Kuhn split: cube corner codes (bit 0 x, bit 1 y, bit 2 z) along the path corner 0 -> e_a -> e_a + e_b -> corner 7.
static const int4 KUHN_TETRAHEDRA[6] =
{
    int4(0, 1, 3, 7), int4(0, 1, 5, 7), int4(0, 2, 3, 7), int4(0, 2, 6, 7), int4(0, 4, 5, 7), int4(0, 4, 6, 7)
};

struct IsoVertex
{
    float3 position;
    float3 normal;
};

// Samples outside the grid read 0 (the CPU outsideValue).
float Value(IsoParams p, int3 c)
{
    if (any(c < 0) || any(c >= int3(p.dims)))
    {
        return 0.0;
    }
    return g_density[uint(c.x) + uint(c.y) * p.dims.x + uint(c.z) * p.dims.x * p.dims.y].w;
}

float3 Gradient(IsoParams p, int3 c)
{
    float inv = 1.0 / (2.0 * p.cellSize);
    return float3(
        (Value(p, c + int3(1, 0, 0)) - Value(p, c - int3(1, 0, 0))) * inv,
        (Value(p, c + int3(0, 1, 0)) - Value(p, c - int3(0, 1, 0))) * inv,
        (Value(p, c + int3(0, 0, 1)) - Value(p, c - int3(0, 0, 1))) * inv);
}

int3 CornerOffset(int code)
{
    return int3(code & 1, (code >> 1) & 1, (code >> 2) & 1);
}

// Vertex on the lattice edge from `lower` to lower + offset(offsetCode).
IsoVertex EdgeVertex(IsoParams p, int3 lower, int offsetCode)
{
    int3 upper = lower + CornerOffset(offsetCode);
    float v0 = Value(p, lower);
    float v1 = Value(p, upper);
    float denom = v1 - v0;
    float t = denom != 0.0 ? (p.iso - v0) / denom : 0.5;
    t = clamp(t, 0.0, 1.0);

    float3 g0 = Gradient(p, lower);
    float3 g1 = Gradient(p, upper);
    float3 normal = -(g0 + (g1 - g0) * t);
    float len = sqrt(dot(normal, normal));
    if (len < MIN_NORMAL_LENGTH)
    {
        normal = float3(0.0, 1.0, 0.0);
    }
    else
    {
        normal /= len;
    }

    float3 p0 = p.origin + (float3(lower) + 0.5) * p.cellSize;
    float3 p1 = p.origin + (float3(upper) + 0.5) * p.cellSize;

    IsoVertex result;
    result.position = p0 + (p1 - p0) * t;
    result.normal = normal;
    return result;
}

// Tetra vertices are in path order, so the lower of two is the one with the smaller tetra index.
IsoVertex TetraEdgeVertex(IsoParams p, int3 base, int4 tetra, int vertexA, int vertexB)
{
    int first = min(vertexA, vertexB);
    int second = max(vertexA, vertexB);
    int lowerCode = tetra[first];
    int offsetCode = tetra[second] ^ lowerCode;
    return EdgeVertex(p, base + CornerOffset(lowerCode), offsetCode);
}

void WriteVertex(uint vertexIndex, IsoVertex v)
{
    uint offset = vertexIndex * VERTEX_STRIDE;
    g_vertices.Store3(offset + 0, asuint(v.position));
    g_vertices.Store3(offset + 12, asuint(v.normal));
    g_vertices.Store4(offset + 24, asuint(float4(1.0, 1.0, 1.0, 1.0)));
    g_vertices.Store2(offset + 40, asuint(float2(0.0, 0.0)));
}

// Appends a triangle wound counter-clockwise seen from outside; `toInside` points toward higher density.
void EmitTriangle(IsoParams p, IsoVertex a, IsoVertex b, IsoVertex c, float3 toInside)
{
    float3 n = cross(b.position - a.position, c.position - a.position);
    if (dot(n, toInside) > 0.0)
    {
        IsoVertex tmp = b;
        b = c;
        c = tmp;
    }

    uint slot;
    g_args.InterlockedAdd(COUNTER_OFFSET, 1, slot);
    if (slot < p.maxTriangles)
    {
        WriteVertex(slot * 3 + 0, a);
        WriteVertex(slot * 3 + 1, b);
        WriteVertex(slot * 3 + 2, c);
    }
}

void ProcessTetrahedron(IsoParams p, int3 base, int4 tetra, float cornerValue[8])
{
    int insideList[4] = { 0, 0, 0, 0 };
    int outsideList[4] = { 0, 0, 0, 0 };
    int insideCount = 0;
    int outsideCount = 0;
    for (int v = 0; v < 4; ++v)
    {
        if (cornerValue[tetra[v]] > p.iso)
        {
            insideList[insideCount++] = v;
        }
        else
        {
            outsideList[outsideCount++] = v;
        }
    }
    if (insideCount == 0 || insideCount == 4)
    {
        return;
    }

    float3 toInside = float3(0.0, 0.0, 0.0);
    for (int i = 0; i < insideCount; ++i)
    {
        float w = 1.0 / float(insideCount);
        toInside += w * (float3(base + CornerOffset(tetra[insideList[i]])) + 0.5) * p.cellSize;
    }
    for (int o = 0; o < outsideCount; ++o)
    {
        float w = -1.0 / float(outsideCount);
        toInside += w * (float3(base + CornerOffset(tetra[outsideList[o]])) + 0.5) * p.cellSize;
    }

    if (insideCount == 1 || outsideCount == 1)
    {
        bool loneInside = insideCount == 1;
        int lone = loneInside ? insideList[0] : outsideList[0];
        int o0, o1, o2;
        if (loneInside)
        {
            o0 = outsideList[0];
            o1 = outsideList[1];
            o2 = outsideList[2];
        }
        else
        {
            o0 = insideList[0];
            o1 = insideList[1];
            o2 = insideList[2];
        }
        IsoVertex e0 = TetraEdgeVertex(p, base, tetra, lone, o0);
        IsoVertex e1 = TetraEdgeVertex(p, base, tetra, lone, o1);
        IsoVertex e2 = TetraEdgeVertex(p, base, tetra, lone, o2);
        EmitTriangle(p, e0, e1, e2, toInside);
        return;
    }

    int a = insideList[0];
    int b = insideList[1];
    int c = outsideList[0];
    int d = outsideList[1];
    IsoVertex ac = TetraEdgeVertex(p, base, tetra, a, c);
    IsoVertex bc = TetraEdgeVertex(p, base, tetra, b, c);
    IsoVertex bd = TetraEdgeVertex(p, base, tetra, b, d);
    IsoVertex ad = TetraEdgeVertex(p, base, tetra, a, d);
    EmitTriangle(p, ac, bc, bd, toInside);
    EmitTriangle(p, ac, bd, ad, toInside);
}

[numthreads(1, 1, 1)]
void ResetMain()
{
    g_args.Store(0, 0);
    g_args.Store(4, 0);
    g_args.Store(8, 0);
    g_args.Store(12, 0);
    g_args.Store(16, 0);
    g_args.Store(COUNTER_OFFSET, 0);
}

[numthreads(4, 4, 4)]
void ExtractMain(uint3 id : SV_DispatchThreadID)
{
    IsoParams p = g_params[0];
    if (any(id >= p.dims + 1))
    {
        return;
    }

    int3 base = int3(id) - 1;
    float cornerValue[8];
    bool anyInside = false;
    bool allInside = true;
    for (int c = 0; c < 8; ++c)
    {
        cornerValue[c] = Value(p, base + CornerOffset(c));
        bool inside = cornerValue[c] > p.iso;
        anyInside = anyInside || inside;
        allInside = allInside && inside;
    }
    if (!anyInside || allInside)
    {
        return;
    }

    for (int t = 0; t < 6; ++t)
    {
        ProcessTetrahedron(p, base, KUHN_TETRAHEDRA[t], cornerValue);
    }
}

[numthreads(1, 1, 1)]
void FinalizeMain()
{
    IsoParams p = g_params[0];
    uint count = g_args.Load(COUNTER_OFFSET);
    uint written = min(count, p.maxTriangles);
    g_args.Store(0, written * 3);
    g_args.Store(4, 1);
    g_args.Store(8, 0);
    g_args.Store(12, 0);
    g_args.Store(16, 0);
}
