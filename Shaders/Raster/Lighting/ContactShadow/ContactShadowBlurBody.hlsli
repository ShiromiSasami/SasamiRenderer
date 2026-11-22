// Body of the contact shadow blur, shared like ContactShadowMaskBody.hlsli. The includer declares
// u_invCameraPV, u_cameraPos and u_reflectionParams (zw = render size) first.
Texture2D SceneDepthTex                 : register(t0);
Texture2D<float4> GBufferNormalTex      : register(t1);
Texture2D<float> ContactShadowInputTex  : register(t2);

#define u_cameraInvPV u_invCameraPV
#include "Shared/Common/WorldPosReconstruction.hlsli"
#undef u_cameraInvPV

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

static const int BLUR_RADIUS = 4;
// exp(-i^2 / (2 * 2^2)), i = 0..4
static const float GAUSSIAN_WEIGHTS[BLUR_RADIUS + 1] = { 1.0, 0.8824969, 0.6065307, 0.3246525, 0.1353353 };
// Plane-distance tolerance as a fraction of the centre pixel's camera distance.
static const float PLANE_TOLERANCE = 0.02;
static const float NORMAL_POWER = 16.0;

float BlurAlong(int2 pixel, int2 direction)
{
    const int2 screenSize = int2(max(u_reflectionParams.zw, float2(1.0, 1.0)));
    const float center = ContactShadowInputTex.Load(int3(pixel, 0));
    const float depth0 = SceneDepthTex.Load(int3(pixel, 0)).r;
    const float4 normal0Sample = GBufferNormalTex.Load(int3(pixel, 0));
    // Reverse-Z sky. Only depth is tested: the DX11 prepass writes w = 1, not the GBuffer's camera distance.
    if (depth0 <= 0.0) {
        return center;
    }
    const float3 N0 = normalize(normal0Sample.xyz * 2.0 - 1.0);
    const float3 P0 = ReconstructWorldPos((float2(pixel) + 0.5) / float2(screenSize), depth0);
    const float invPlaneTolerance = 1.0 / max(PLANE_TOLERANCE * length(P0 - u_cameraPos.xyz), 1e-4);

    float sum = center * GAUSSIAN_WEIGHTS[0];
    float weightSum = GAUSSIAN_WEIGHTS[0];
    [unroll]
    for (int i = 1; i <= BLUR_RADIUS; ++i) {
        [unroll]
        for (int side = -1; side <= 1; side += 2) {
            const int2 tap = pixel + direction * (i * side);
            if (any(tap < 0) || any(tap >= screenSize)) {
                continue;
            }
            const float depth = SceneDepthTex.Load(int3(tap, 0)).r;
            const float4 normalSample = GBufferNormalTex.Load(int3(tap, 0));
            if (depth <= 0.0) {
                continue;
            }
            const float3 N = normalize(normalSample.xyz * 2.0 - 1.0);
            const float3 P = ReconstructWorldPos((float2(tap) + 0.5) / float2(screenSize), depth);
            const float planeWeight = exp(-abs(dot(N0, P - P0)) * invPlaneTolerance);
            const float normalWeight = pow(saturate(dot(N0, N)), NORMAL_POWER);
            const float weight = GAUSSIAN_WEIGHTS[i] * planeWeight * normalWeight;
            sum += ContactShadowInputTex.Load(int3(tap, 0)) * weight;
            weightSum += weight;
        }
    }
    return sum / weightSum;
}

float PSBlurH(PSInput input) : SV_TARGET
{
    return BlurAlong(int2(input.pos.xy), int2(1, 0));
}

float PSBlurV(PSInput input) : SV_TARGET
{
    return BlurAlong(int2(input.pos.xy), int2(0, 1));
}
