// OceanSurface_VS.hlsl
// Passes a CPU-displaced ocean mesh (OceanSurfaceRenderPass) through to OceanSurface_PS. The vertices are
// already in world space; the vertex colour carries per-vertex shading inputs, not a colour:
//   r = foam amount 0..1, g = water depth to the sea bed (m), b = displaced height above the rest level (m).

cbuffer CameraCB : register(b0)
{
    row_major float4x4 viewProj;
    row_major float4x4 world;
    float4 extra0;
    float4 extra1;
    float4 extra2;
    float4 extra3;
    float4 extra4;
    float4 extra5;
    float4 extra6;
};

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float3 color    : COLOR;      // rgb of Vertex::color; the RHI has no RGBA32F vertex format
};

struct PSInput
{
    float4 svPosition  : SV_POSITION;
    float3 worldPos    : TEXCOORD0;
    float3 worldNormal : TEXCOORD1;
    float3 shading     : TEXCOORD2;   // foam, depth, crest height
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    output.worldPos = input.position;
    output.svPosition = mul(float4(input.position, 1.0f), viewProj);
    output.worldNormal = input.normal;
    output.shading = input.color;
    return output;
}
