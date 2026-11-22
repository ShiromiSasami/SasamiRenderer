// Body of the contact shadow mask pass, shared by ContactShadowMask_PS (D3D12, LightCB) and
// Native/NativeContactShadowMask_PS (DX11 forward path, its own constant buffer). The includer
// declares u_contactShadowParams, u_cameraPV, u_invCameraPV, u_cameraPos, u_reflectionParams (zw =
// render size) and u_dirDir (xyz = direction the light travels) first. Compiles with DXC and FXC.
Texture2D SceneDepthTex            : register(t0);
Texture2D<float4> GBufferNormalTex : register(t1);
SamplerState LinearWrap            : register(s0);

#include "Raster/Lighting/PBR/PBR_ContactShadow.hlsli"

#define u_cameraInvPV u_invCameraPV
#include "Shared/Common/WorldPosReconstruction.hlsli"
#undef u_cameraInvPV

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

float PSMain(PSInput input) : SV_TARGET
{
    // Same pixel / uv derivation as DeferredLighting_PS, so the reconstructed position and the
    // IGN jitter match the old inline evaluation exactly.
    const float2 screenSize = max(u_reflectionParams.zw, float2(1.0, 1.0));
    const uint2 pixel = uint2(min(floor(input.pos.xy), screenSize - 1.0));
    const float2 uv = saturate((float2(pixel) + 0.5) / screenSize);

    const float depth = SceneDepthTex.Load(int3(pixel, 0)).r;
    const float4 normalSample = GBufferNormalTex.Load(int3(pixel, 0));
    // Reverse-Z sky (depth 0): nothing to shadow.
    if (depth <= 0.0) {
        return 1.0;
    }
    const float3 N = normalize(normalSample.xyz * 2.0 - 1.0);
    const float3 Ld = normalize(-u_dirDir.xyz);
    // DeferredLighting only applies the contact shadow where N.L > 0.
    if (dot(N, Ld) <= 0.0) {
        return 1.0;
    }
    const float3 worldPos = ReconstructWorldPos(uv, depth);
    return ComputeDirectionalContactShadow(worldPos, N, Ld);
}
