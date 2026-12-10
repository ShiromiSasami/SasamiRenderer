// ToonEdge_PS.hlsl
// Screen-space toon outline, the "Laplacian + Fresnel" option of `toon.outline mode=`. Drawn full screen
// after Lighting (and the inverted hull) and alpha-blended onto SceneColor in the outline colour; only
// pixels whose own or sampled neighbour surface is toon-shaded (or StylizedPbr with `stylized outline=1`)
// get lines; `toon` below means "lined".
//  1. Laplacian: 4 x centre - (left + right + up + down) of the linear camera distance (GBuffer normal .w),
//     relative to the centre distance, and of the normals. It answers on both sides of an edge, so lines
//     appear on the inner and outer side, including creases and overlaps inside the object.
//  2. Inner band: a pixel belongs to the band when a neighbour `innerBandPx` away is farther, by more than
//     the depth threshold, than the centre's surface extrapolated there, i.e. it lies within that many
//     pixels inside a silhouette. Laid over the
//     Laplacian line, the band covers its branches and gaps near the silhouette (visual overlap, not removal).
//  3. Fresnel: pow(1 - saturate(N.V), power) * strength, applied only inside the inner band
//     (FresnelMask = Fresnel * InnerBandMask), so the band follows the view angle and does not reach
//     surfaces that face the camera.
//  4. Composite: line = max(Laplacian, FresnelMask).
// The method description came from the user (2026-11-03); the weights and thresholds are look values.
#include "Shared/Common/LightCB.hlsli"
#include "Raster/Lighting/PBR/PBR_BRDF.hlsli"

Texture2D SceneDepthTex                     : register(t0);
Texture2D<float4> GBufferNormalTex          : register(t1);
Texture2D<float4> GBufferSpecularWorkflowTex : register(t2);

#define u_cameraInvPV u_invCameraPV
#include "Shared/Common/WorldPosReconstruction.hlsli"
#undef u_cameraInvPV

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

// Camera distance used for sky / no-GBuffer pixels, so a silhouette against the sky is a large jump.
static const float SKY_DISTANCE = 1.0e4;

struct EdgeSample
{
    float  distance;
    float3 normal;
    bool   toon;
};

EdgeSample LoadSample(int2 pixel, int2 screenSize)
{
    EdgeSample s;
    pixel = clamp(pixel, int2(0, 0), screenSize - 1);
    const float4 n = GBufferNormalTex.Load(int3(pixel, 0));
    const bool valid = n.w > 0.0;
    s.distance = valid ? n.w : SKY_DISTANCE;
    s.normal = valid ? normalize(n.xyz * 2.0 - 1.0) : float3(0.0, 0.0, 0.0);
    // Toon pixels get lines unless the toon mode is hull only (z = 0); StylizedPbr pixels when w = 1.
    const float selector = GBufferSpecularWorkflowTex.Load(int3(pixel, 0)).a;
    s.toon = valid && ((u_toonEdge2.z > 0.5 && IsToonShading(selector)) ||
                       (u_toonEdge2.w > 0.5 && IsStylizedPbrShading(selector)));
    return s;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    const int2 screenSize = int2(max(u_reflectionParams.zw, float2(1.0, 1.0)));
    const int2 pixel = int2(input.pos.xy);
    const int width = max((int)round(u_toonEdge.z), 1);
    const int band = (int)round(u_toonEdge.w);

    static const int2 DIRECTIONS[4] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1) };
    const EdgeSample c = LoadSample(pixel, screenSize);

    // 1. Laplacian of distance and normal.
    float distanceSum = 0.0;
    float3 normalSum = 0.0;
    bool anyToon = c.toon;
    [unroll]
    for (int i = 0; i < 4; ++i) {
        const EdgeSample s = LoadSample(pixel + DIRECTIONS[i] * width, screenSize);
        distanceSum += min(s.distance, SKY_DISTANCE);
        normalSum += s.normal;
        anyToon = anyToon || s.toon;
    }
    if (!anyToon) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    const float nearDistance = min(c.distance, SKY_DISTANCE);
    // Relative, so the threshold works at any range; capped because the sky makes it explode.
    const float depthLaplacian = min(abs(4.0 * nearDistance - distanceSum) / max(nearDistance, 1e-3), 4.0);
    const float normalLaplacian = (c.distance < SKY_DISTANCE) ? length(4.0 * c.normal - normalSum) : 0.0;
    const float depthLine = smoothstep(u_toonEdge.x, u_toonEdge.x * 2.0, depthLaplacian);
    const float normalLine = smoothstep(u_toonEdge.y, u_toonEdge.y * 1.5, normalLaplacian);
    float edge = max(depthLine, normalLine);

    // 2 + 3. Inner band masked by Fresnel (toon pixels only: the band lives inside the object).
    if (band > 0 && c.toon) {
        // Compare each neighbour with the distance the centre's own surface predicts there (linear
        // extrapolation from the opposite neighbour): a plain "farther by x%" test also fires all over a
        // floor seen at a grazing angle, whose distance grows fast from pixel to pixel.
        float innerBand = 0.0;
        [unroll]
        for (int i = 0; i < 4; ++i) {
            const EdgeSample s = LoadSample(pixel + DIRECTIONS[i] * band, screenSize);
            const EdgeSample o = LoadSample(pixel - DIRECTIONS[i] * band, screenSize);
            const float predicted = (o.distance < SKY_DISTANCE) ? 2.0 * c.distance - o.distance : c.distance;
            if ((s.distance - max(predicted, c.distance)) / max(c.distance, 1e-3) > u_toonEdge.x) {
                innerBand = 1.0;
            }
        }
        if (innerBand > 0.0) {
            const float depth = SceneDepthTex.Load(int3(pixel, 0)).r;
            const float3 worldPos = ReconstructWorldPos((float2(pixel) + 0.5) / float2(screenSize), depth);
            const float3 V = normalize(u_cameraPos.xyz - worldPos);
            const float fresnel = pow(1.0 - saturate(dot(c.normal, V)), max(u_toonEdge2.x, 1e-3));
            edge = max(edge, saturate(fresnel * u_toonEdge2.y) * innerBand);
        }
    }

    return float4(u_toonOutline.yzw, saturate(edge));
}
