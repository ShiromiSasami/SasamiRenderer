#ifndef SASAMI_PBR_CONTACT_SHADOW_HLSLI
#define SASAMI_PBR_CONTACT_SHADOW_HLSLI

// Needs LightCB (u_contactShadowParams, u_cameraPV, u_invCameraPV, u_cameraPos, u_reflectionParams),
// `Texture2D SceneDepthTex` and `SamplerState LinearWrap` declared by the including shader.

// Screen-space contact shadow, marched in world space and compared in LINEAR depth.
//
// The comparison used to be done directly on reverse-Z NDC depth
// (`sceneDepth - thickness > sampleNdc.z`) with `thickness` expressed in NDC units.
// NDC depth goes as ~near/distance, so a single NDC value means a wildly different
// world thickness depending on range: with near = 0.0122 a 0.0025 NDC window is
// ~20 cm of world separation at 1 m but ~20 m at 10 m. That is what made the effect
// vanish up close (it demanded an impossibly large separation), snap on at mid range,
// and swing whenever the camera moved. UE's ShadowRayCast and Filament's
// screenSpaceContactShadow both compare in linear depth; this does the same, in metres.
float ComputeContactShadowAlongRay(float3 worldPos, float3 normal, float3 rayDir, float maxDistanceIn)
{
    // u_reflectionParams.zw is screen resolution in pixels, not a flag; it was never a
    // meaningful gate here (always > 0.5 for any real viewport). u_contactShadowParams.x
    // is the real enable/disable toggle.
    if (u_contactShadowParams.x < 0.5) {
        return 1.0;
    }

    const int stepCount = max((int)u_contactShadowParams.w, 1);
    const float maxDistance = max(maxDistanceIn, 1e-3);
    // World-space (metres) occluder thickness. A sample only counts as shadowed while it
    // sits between the visible surface and `thickness` behind it; bounding the window is
    // what stops a near silhouette from shadowing the whole background, and is Filament's
    // `abs(tolerance - dz) < tolerance` test in world units.
    const float thickness = max(u_contactShadowParams.z, 1e-3);
    const float stepLength = maxDistance / stepCount;

    // Offset the ray origin slightly to reduce immediate self hits.
    float3 rayOrigin = worldPos + normal * stepLength * 0.25;

    const float originDistance = length(rayOrigin - u_cameraPos.xyz);
    const float endDistance = length(rayOrigin + rayDir * maxDistance - u_cameraPos.xyz);

    // Filament derives its tolerance from the ray's own view-depth span divided by the
    // step count, which guarantees the acceptance window is never narrower than the depth
    // the ray crosses in one step (otherwise a true contact can fall between two samples).
    // Keep that as a floor on the window; the user thickness is the other floor, and takes
    // over when the ray runs perpendicular to the view direction and the span collapses.
    const float perStepDepthSpan = abs(endDistance - originDistance) / stepCount;
    const float depthWindow = max(thickness, 2.0 * perStepDepthSpan);

    // Depth-buffer precision and the inverse-PV round-trip both degrade with distance, so
    // the self-intersection guard has to be relative rather than a fixed epsilon.
    const float selfBias = max(originDistance * 2.0e-4, 5.0e-4);

    // Per-pixel start jitter in [0, 1) of one step, Interleaved Gradient Noise (Jimenez 2014,
    // "Next Generation Post Processing in Call of Duty: Advanced Warfare"). The pixel position
    // is recovered from the receiver's own screen projection (u_reflectionParams.zw = screen
    // size). The constant buffer has no frame index, so this is spatial-only (no temporal term).
    float2 pixelPos = float2(0.0, 0.0);
    {
        float4 receiverClip = mul(float4(worldPos, 1.0), u_cameraPV);
        if (receiverClip.w > 1e-5) {
            float2 receiverUv = float2(receiverClip.x / receiverClip.w * 0.5 + 0.5,
                                       -receiverClip.y / receiverClip.w * 0.5 + 0.5);
            pixelPos = floor(receiverUv * u_reflectionParams.zw);
        }
    }
    const float startJitter = frac(52.9829189 * frac(dot(pixelPos, float2(0.06711056, 0.00583715))));

    [loop]
    for (int stepIndex = 1; stepIndex <= stepCount; ++stepIndex) {
        float3 samplePos = rayOrigin + rayDir * (stepLength * (stepIndex - 1.0 + startJitter));
        float4 sampleClip = mul(float4(samplePos, 1.0), u_cameraPV);
        if (sampleClip.w <= 1e-5) {
            continue;
        }

        float3 sampleNdc = sampleClip.xyz / sampleClip.w;
        float2 sampleUv = float2(sampleNdc.x * 0.5 + 0.5, -sampleNdc.y * 0.5 + 0.5);
        if (any(sampleUv < 0.0) || any(sampleUv > 1.0)) {
            continue;
        }

        float sceneDepth = SceneDepthTex.SampleLevel(LinearWrap, sampleUv, 0).r;
        // Reverse-Z: the near plane is 1 and the far plane is 0. Both ends are degenerate --
        // a depth sitting exactly on the near plane carries no usable occlusion, and the far
        // plane means nothing was ever written there (sky), so there is nothing to occlude with.
        if (sceneDepth >= 1.0 - 1e-5 || sceneDepth <= 1e-6) {
            continue;
        }

        // The visible surface at `sampleUv` and `samplePos` are collinear with the camera
        // (sampleUv *is* samplePos projected), so the difference of their camera distances is
        // their exact world-space separation along that view ray. This needs no near/far
        // constants and is linear by construction.
        float4 sceneClip = float4(sampleNdc.xy, sceneDepth, 1.0);
        float4 sceneWorldH = mul(sceneClip, u_invCameraPV);
        float3 scenePos = sceneWorldH.xyz / max(sceneWorldH.w, 1e-6);

        float sceneDistance = length(scenePos - u_cameraPos.xyz);
        float sampleDistance = length(samplePos - u_cameraPos.xyz);
        // Positive means the sample lies behind the visible surface, i.e. it is occluded.
        float delta = sampleDistance - sceneDistance;

        if (delta > selfBias && delta < selfBias + depthWindow) {
            return 0.0;
        }
    }

    return 1.0;
}

float ComputeDirectionalContactShadow(float3 worldPos, float3 normal, float3 lightDir)
{
    return ComputeContactShadowAlongRay(worldPos, normal, lightDir, u_contactShadowParams.y);
}

// Screen-space contact shadow for point/spot lights (UE contact shadows /
// Filament punctual screenSpaceContactShadow): march toward the light position,
// never past it.
float ComputePunctualContactShadow(float3 worldPos, float3 normal, float3 lightDir, float distToLight)
{
    return ComputeContactShadowAlongRay(worldPos, normal, lightDir,
                                        min(u_contactShadowParams.y, distToLight));
}

#endif // SASAMI_PBR_CONTACT_SHADOW_HLSLI
