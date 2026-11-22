// ToonOutline_VS.hlsl
// Vertex shader for the toon inverted-hull outline pass. Pushes each vertex out
// along its world-space normal, so the back faces of the pushed-out hull render as a
// silhouette line around the mesh when rasterized with front-face culling. The push is
// a constant pixel width (u_toonOutline2.x, scaled by view depth, capped at
// u_toonOutline2.y metres) or, with u_toonOutline2.x = 0, the fixed world width u_toonOutline.x.
//
// Stream 0 is the opaque G-Buffer vertex layout (same vertex buffer, same stride) so
// this shader can share the geometry draw calls. Stream 1 (OUTLINENORMAL) carries the
// smoothed outline normal (OutlineNormalBuilder: position-welded, angle-weighted), so
// split-normal hard edges push every copy of a corner the same way and the hull stays
// closed. MeshBuffer binds the mesh's own NORMAL there when it has none.

cbuffer CameraCB : register(b0)
{
    row_major float4x4 u_mvp;
    row_major float4x4 u_world;
}

#include "Shared/Common/LightCB.hlsli"
#include "Shared/Common/NormalMatrix.hlsli"

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float4 color    : COLOR;
    float2 uv       : TEXCOORD;
    float3 outlineNormal : OUTLINENORMAL;
};

struct VSOutput
{
    float4 position : SV_POSITION;
};

VSOutput VSMain(VSInput input)
{
    VSOutput o;

    // Zero (or negative) width means outlines are disabled. This pass is always
    // part of the draw sequence, so rather than gating it from the CPU side, throw
    // every vertex outside the clip volume here -- the resulting triangles are
    // degenerate and produce no pixels.
    if (u_toonOutline.x <= 0.0)
    {
        o.position = float4(0.0, 0.0, -2.0, 1.0);
        return o;
    }

    const float3x3 worldToObject = ComputeWorldToObject3x3();
    float4 worldPos = mul(float4(input.position, 1.0), u_world);
    // See NormalMatrix.hlsli: matrix-first mul() applies transpose(inverse(W)) to
    // match the row-vector position transform above.
    // A zero stream (nothing bound) falls back to the shading normal.
    const float3 objectN = dot(input.outlineNormal, input.outlineNormal) > 0.25 ? input.outlineNormal : input.normal;
    float3 worldN = normalize(mul(worldToObject, objectN));

    float width = u_toonOutline.x;
    if (u_toonOutline2.x > 0.0)
    {
        // World size of one pixel at this vertex: 2 w / (H * P11). With row vectors the
        // y column of PV is the view's unit up axis times P11 (ViewProjection.h), so its
        // xyz length is P11 for both perspective and ortho; w is the view depth (1 for ortho).
        const float viewDepth = max(mul(worldPos, u_cameraPV).w, 1e-4);
        const float p11 = max(length(float3(u_cameraPV[0][1], u_cameraPV[1][1], u_cameraPV[2][1])), 1e-6);
        const float pixelWorld = 2.0 * viewDepth / (max(u_reflectionParams.w, 1.0) * p11);
        width = u_toonOutline2.x * pixelWorld;
        if (u_toonOutline2.y > 0.0)
        {
            width = min(width, u_toonOutline2.y);
        }
    }
    worldPos.xyz += worldN * width;

    o.position = mul(worldPos, u_cameraPV);
    return o;
}
