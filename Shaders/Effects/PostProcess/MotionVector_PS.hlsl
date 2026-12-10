// MotionVector_PS.hlsl -- camera motion vectors for temporal upscaling (Docs/Notes/temporal-upscaling-prereqs.md).
//
// Each pixel's depth is unprojected with this frame's (jittered) inverse view-projection and projected
// with the previous frame's unjittered view-projection. Output RG = previous UV - current unjittered UV,
// the direction FSR2 / DLSS expect (current -> previous, UV units). Camera motion only: moving or skinned
// objects get the motion of the static world behind the same depth.
//
// The point stays homogeneous (no divide by w before reprojecting). The cameras use a finite far plane, so
// the sky at reverse-Z depth 0 reprojects as a point on the far plane: it gets the rotation plus a small
// translation term (camera move / far distance), not the zero translation a true infinite sky would have.

Texture2D SceneDepthTex : register(t11);

cbuffer MotionVectorCB : register(b0)
{
    row_major float4x4 u_prevPV;        // previous frame, unjittered
    row_major float4x4 u_cameraInvPV;   // this frame, jittered (the depth was rasterized with it)
    float4 u_mvParams;                  // xy this frame's jitter in UV, z 1 = previous PV valid, w unused
};

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float4 PSMain(PSInput i) : SV_TARGET
{
    if (u_mvParams.z < 0.5f) {
        return float4(0.0f, 0.0f, 0.0f, 0.0f);
    }
    const float depth = SceneDepthTex.Load(int3(int2(i.pos.xy), 0)).r;
    const float4 ndc = float4(i.uv.x * 2.0f - 1.0f, (1.0f - i.uv.y) * 2.0f - 1.0f, depth, 1.0f);
    const float4 worldH = mul(ndc, u_cameraInvPV);
    const float4 prevClip = mul(worldH, u_prevPV);
    if (prevClip.w <= 1e-6f) {
        // Behind the previous camera: no valid history. (0,0) would read as "static" and pull in whatever the
        // history has at this pixel; uv + 2 is off-screen for every uv, so TAA drops the history when it picks
        // this vector (FSR gets the same off-screen vector; how the SDK treats it is not verified).
        return float4(2.0f, 2.0f, 0.0f, 0.0f);
    }
    const float2 prevUv = prevClip.xy / prevClip.w * float2(0.5f, -0.5f) + 0.5f;
    const float2 currentUv = i.uv - u_mvParams.xy;
    return float4(prevUv - currentUv, 0.0f, 0.0f);
}
