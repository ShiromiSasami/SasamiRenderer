// Lightmap L2 screen resolve (LightmapResolveRenderPass): draws the lightmapped meshes with their
// world positions (pretransformed on the CPU) and their UV2, so the PS can look the page up per pixel.

cbuffer CameraCB : register(b0)
{
    row_major float4x4 u_viewProj;
    row_major float4x4 u_unused;
    float4 u_cameraPos;  // xyz
    float4 u_pageSize;   // x = width, y = height (texels)
};

struct VSIn
{
    float3 worldPos : POSITION;
    float2 uv2      : TEXCOORD0;
};

struct VSOut
{
    float4 position : SV_Position;
    float3 worldPos : TEXCOORD0;
    float2 uv2      : TEXCOORD1;
};

VSOut VSMain(VSIn input)
{
    VSOut o;
    o.position = mul(float4(input.worldPos, 1.0), u_viewProj);
    o.worldPos = input.worldPos;
    o.uv2 = input.uv2;
    return o;
}
