// ToonOutlineWidth.hlsli
// Push distance of the inverted-hull outline at one world position, shared by ToonOutline_VS
// (static meshes) and ToonOutlineSkinned_VS. Needs LightCB.hlsli (u_toonOutline, u_toonOutline2,
// u_cameraPV, u_reflectionParams). A constant pixel width (u_toonOutline2.x, scaled by view depth,
// capped at u_toonOutline2.y metres) or, with u_toonOutline2.x = 0, the fixed world width u_toonOutline.x.

float ToonOutlineWidth(float4 worldPos)
{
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
    return width;
}
