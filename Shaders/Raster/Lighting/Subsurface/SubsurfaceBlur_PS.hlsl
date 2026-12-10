// Separable screen-space subsurface scattering (Jimenez et al. 2015, "Separable Subsurface Scattering").
// DeferredLighting PSMainSubsurface leaves the diffuse light of ShadingModel::Subsurface pixels in t2;
// PSBlurH blurs it along x into "SubsurfaceBlurTemp", PSBlurV along y and adds the result onto SceneColor.
//
// The 1D profile per colour channel is Burley's normalized diffusion shape (Christensen & Burley 2015)
//   R(x) = exp(-x / d) + exp(-x / (3 d)),  d = radius / 8,
// where radius = (GBuffer specular workflow rgb ratio) * LightCB u_subsurfaceParams.y metres: the
// distance at which the profile has fallen to about 3.5 % of its peak. Applying it once per axis is the
// usual separable approximation, not the exact radial profile.
//
// SUBSURFACE_TAPS taps per side at a uniform step (at least one pixel) cover the largest channel radius;
// weights are normalized per channel. A tap on a non-Subsurface pixel, or one whose camera distance
// differs from the centre by more than the radius, falls back towards the centre colour (Jimenez's
// "follow surface" step), so light does not bleed across silhouettes onto the background.

#include "Shared/Common/LightCB.hlsli"
#include "Raster/Lighting/PBR/PBR_BRDF.hlsli"

Texture2D SceneDepthTex                     : register(t0);
Texture2D<float4> GBufferNormalTex          : register(t1);
Texture2D<float4> SubsurfaceInputTex        : register(t2);
Texture2D<float4> GBufferSpecularWorkflowTex : register(t3);

#define u_cameraInvPV u_invCameraPV
#include "Shared/Common/WorldPosReconstruction.hlsli"
#undef u_cameraInvPV

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

static const int SUBSURFACE_TAPS = 8;
// Upper bound on the kernel's reach in pixels, so a surface right in front of the camera stays affordable.
static const float SUBSURFACE_MAX_RANGE_PX = 96.0;

float3 BurleyProfile(float x, float3 d)
{
    return exp(-x / d) + exp(-x / (3.0 * d));
}

float4 BlurAlong(int2 pixel, int2 direction)
{
    const float4 center = SubsurfaceInputTex.Load(int3(pixel, 0));
    const float4 workflow0 = GBufferSpecularWorkflowTex.Load(int3(pixel, 0));
    const float depth0 = SceneDepthTex.Load(int3(pixel, 0)).r;
    // a = 0: not a Subsurface pixel (PSMainSubsurface writes 0 there); add nothing.
    if (center.a < 0.5 || depth0 <= 0.0 || u_subsurfaceParams.x < 0.5 || !IsSubsurfaceShading(workflow0.a)) {
        return float4(center.rgb, center.a);
    }

    const int2 screenSize = int2(max(u_reflectionParams.zw, float2(1.0, 1.0)));
    const float3 radius = max(workflow0.rgb * u_subsurfaceParams.y, 1e-5);
    const float maxRadius = max(radius.r, max(radius.g, radius.b));
    // World size of one pixel along the blur direction at the centre's depth.
    const float2 invSize = 1.0 / float2(screenSize);
    const float3 P0 = ReconstructWorldPos((float2(pixel) + 0.5) * invSize, depth0);
    const float3 P1 = ReconstructWorldPos((float2(pixel + direction) + 0.5) * invSize, depth0);
    const float metresPerPixel = max(length(P1 - P0), 1e-6);
    const float rangePx = min(maxRadius / metresPerPixel, SUBSURFACE_MAX_RANGE_PX);
    if (rangePx < 1.0) {
        return center;
    }
    const float stepPx = max(rangePx / SUBSURFACE_TAPS, 1.0);
    const float3 d = SubsurfaceBurleyD(workflow0.rgb, u_subsurfaceParams.y);
    const float distance0 = GBufferNormalTex.Load(int3(pixel, 0)).w;

    float3 sum = center.rgb * BurleyProfile(0.0, d);
    float3 weightSum = BurleyProfile(0.0, d);
    [unroll]
    for (int i = 1; i <= SUBSURFACE_TAPS; ++i) {
        const int offset = (int)round(i * stepPx);
        if (offset > rangePx + 0.5) {
            break;
        }
        const float3 weight = BurleyProfile(offset * metresPerPixel, d);
        [unroll]
        for (int side = -1; side <= 1; side += 2) {
            const int2 tap = clamp(pixel + direction * (offset * side), int2(0, 0), screenSize - 1);
            float3 color = SubsurfaceInputTex.Load(int3(tap, 0)).rgb;
            const bool sameMaterial = IsSubsurfaceShading(GBufferSpecularWorkflowTex.Load(int3(tap, 0)).a)
                                   && SceneDepthTex.Load(int3(tap, 0)).r > 0.0;
            const float distance = GBufferNormalTex.Load(int3(tap, 0)).w;
            const float follow = sameMaterial ? saturate(abs(distance - distance0) / maxRadius) : 1.0;
            color = lerp(color, center.rgb, follow);
            sum += color * weight;
            weightSum += weight;
        }
    }
    return float4(sum / weightSum, 1.0);
}

float4 PSBlurH(PSInput input) : SV_TARGET
{
    return BlurAlong(int2(input.pos.xy), int2(1, 0));
}

// Additive onto SceneColor (alpha kept); non-Subsurface pixels return 0.
float4 PSBlurV(PSInput input) : SV_TARGET
{
    const float4 blurred = BlurAlong(int2(input.pos.xy), int2(0, 1));
    return float4(blurred.rgb * blurred.a, 0.0);
}
