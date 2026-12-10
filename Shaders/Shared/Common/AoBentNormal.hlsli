#ifndef SASAMI_AO_BENT_NORMAL_HLSLI
#define SASAMI_AO_BENT_NORMAL_HLSLI

// GTAO bent normal (Hi-Z tracker H4c). With u_ssaoStability2.w set, SSAO.sir writes the runtime AO target as
// (visibility, bentNormal * 0.5 + 0.5) and the blur carries all four channels. Shared by DeferredLighting_PS
// (DX12) and the DX11 / Vulkan native mesh shaders; OpenGLShaderSources.cpp transcribes DecodeAoBentNormal.
// FXC (SM5) and DXC compatible.

// World-space bent normal from a runtime AO sample. A bent normal behind the surface (the AO pass flips a
// normal that faces away from the camera) or one the blur averaged away keeps n.
float3 DecodeAoBentNormal(float4 aoSample, float3 n)
{
    const float3 b = aoSample.gba * 2.0 - 1.0;
    const float len = length(b);
    if (len < 0.1 || dot(b, n) <= 0.0) {
        return n;
    }
    return b / len;
}

// Fraction of the reflection lobe's cone inside the visibility cone (Jimenez et al. 2016's specular occlusion,
// with closed-form approximations instead of their table):
// - visibility cone: axis = bent normal, cos(half angle) = sqrt(1 - visibility) (cosine-weighted AO of a cone);
// - reflection cone: the GGX lobe as a Phong lobe of power 2 / a^2 - 2 (a = roughness^2), half angle
//   acos(0.244^(1 / (power + 1))) (Uludag 2014, "Hi-Z Screen-Space Cone-Traced Reflections", GPU Pro 5);
// - cap intersection: the smoothstep approximation of Oat & Sander 2007, "Ambient Aperture Lighting".
// The constants come from those sources and are not fitted to this renderer.
float AoBentNormalSpecularOcclusion(float3 bentNormal, float visibility, float3 reflectionDir, float roughness)
{
    const float cosVis = sqrt(saturate(1.0 - visibility));
    const float a = max(roughness * roughness, 1e-3);
    const float power = 2.0 / (a * a) - 2.0;
    const float cosSpec = pow(0.244, 1.0 / (power + 1.0));
    const float visAngle = acos(cosVis);
    const float specAngle = acos(cosSpec);
    const float between = acos(clamp(dot(bentNormal, reflectionDir), -1.0, 1.0));
    const float angleDiff = abs(visAngle - specAngle);
    const float overlap = 1.0 - smoothstep(0.0, 1.0,
        saturate((between - angleDiff) / max(visAngle + specAngle - angleDiff, 1e-4)));
    // Intersection over the reflection cap; a cap's solid angle is 2 pi (1 - cos) and the 2 pi cancels. A
    // reflection cone narrower than the visibility cone fits whole (ratio 1; also avoids 1 - cosSpec ~ 0).
    const float capRatio = (cosSpec >= cosVis) ? 1.0 : (1.0 - cosVis) / (1.0 - cosSpec);
    return saturate(overlap * capRatio);
}

#endif // SASAMI_AO_BENT_NORMAL_HLSLI
