// NativeMeshCommon.hlsli -- resources, PSInput and PSMain shared by the Vulkan native mesh shaders
// (NativeMesh.hlsl and NativeMeshSkinned.hlsl). Each of those keeps only its VSInput and VSMain (plus
// the bone matrices for the skinned one). Vulkan bakes VS+PS into one VkPipeline, so each pipeline
// still compiles its own copy of PSMain; this file only stops the two copies from drifting apart.
//
// The one binding that differs is g_frame: the skinned shader puts g_bones at b0/space1, so it
// defines NATIVE_MESH_FRAME_REGISTER as b1 before including this file.

// Chan 2018 micro-shadowing, shared verbatim with the D3D12 lighting passes so the two cannot
// drift apart. Resolved through DXC's -I <shader root> (ShaderCompilationService), the same
// mechanism every other shared header under Shaders/ relies on.
#include "Shared/Common/MicroShadowing.hlsli"
#include "Shared/Common/AoBentNormal.hlsli"
#include "../../Native/NativePbr.hlsli"
#include "../../Native/NativeShadow.hlsli"
#include "../../Native/NativeTonemap.hlsli"
#include "../../Native/NativeLighting.hlsli"

#ifndef NATIVE_MESH_FRAME_REGISTER
#define NATIVE_MESH_FRAME_REGISTER b0
#endif

struct MeshPushConstants
{
    // Per-draw data only; view/projection and the light moved out to g_frame below since they are
    // the same for every draw this frame (VulkanNativeMeshPushConstants must fit Vulkan's
    // guaranteed 128-byte push constant minimum -- see its static_assert).
    row_major float4x4 model;
    float4 baseColor;
    // xyz = emissive, w = roughness.
    float4 emissiveRoughness;
    // x = metallic, yzw = unused.
    float4 materialParams;
};

[[vk::push_constant]]
ConstantBuffer<MeshPushConstants> g_mesh : register(b0);

// Per-frame constants shared by every draw this frame, matching VulkanNativeMeshFrameConstants
// (VulkanGraphicsDeviceUtils.h) field-for-field. DXC's Vulkan register-shift table
// (ShaderCompilationService.cpp) only remaps space0; space1 registers pass through unshifted, so
// b0/space1 lands at Vulkan set=1, binding=0 (binding=1 for the skinned shader, whose set=1 also
// carries the bone matrices at binding=0; see VulkanGraphicsDeviceSkinnedMesh.cpp).
struct FrameConstants
{
    row_major float4x4 viewProjection;
    row_major float4x4 lightViewProjection;
    // x = shadow depth bias, y = shadow normal bias, z = shadow map texel world size,
    // w = shadow map resolution, or 0 if shadows are disabled/unavailable this frame.
    float4 shadowParams;
    // x = 1 when a refreshed runtime-AO texture is bound at t4 this frame (0 => the white dummy,
    // so runtimeAo reads 1.0 and drops out), yz = inverse render resolution for the screen-space
    // lookup, w = tonemap exposure (RenderSettings::exposure). Mirrors DirectX 11's u_featureFlags.z / u_featureFlags2.zw.
    float4 aoParams;
    // xyz = direction the light travels (shaders negate it to get l), w = intensity.
    float4 lightDirIntensity;
    // rgb = light colour, w = 1 when the ambient cube at t1 is bound.
    float4 lightColor;
    // xyz = camera world position, w = 1 when image-based ambient is enabled.
    float4 cameraPosFlags;
    // x = 1 to tonemap + gamma-encode (RhiBackendMeshFrameDesc::enablePostProcess). DirectX 11's u_featureFlags2.x.
    float4 postParams;
};
ConstantBuffer<FrameConstants> g_frame : register(NATIVE_MESH_FRAME_REGISTER, space1);

Texture2D<float4> g_albedo  : register(t0);
SamplerState      g_sampler : register(s0);

// Low-resolution environment cube used as diffuse ambient (see Skybox::GetNativeAmbientCubemapSrv).
// A distinct register from g_albedo/g_sampler above (t1/s1, not t0/s0) so the Vulkan backend can bind
// both in the same descriptor set (see GetOrCreateNativeMeshTextureDescriptorSet).
TextureCube<float4> g_ambientCube    : register(t1);
SamplerState         g_ambientSampler : register(s1);

// Material AO (t2/s2 -- see GetOrCreateNativeMeshTextureDescriptorSet). The Vulkan backend only
// binds a real texture here when the draw's texture holds occlusion in R: a packed glTF ORM image on
// the static path, glTF's dedicated occlusionTexture on the skinned path (ModelLoaderSkinned.cpp,
// RhiBackendSkinnedMeshDrawDesc::occlusionSlotHasAo). Otherwise it binds the 1x1 white dummy so .r
// reads as 1.0 (no occlusion).
Texture2D<float4> g_occlusion       : register(t2);
SamplerState       g_occlusionSampler : register(s2);

// Directional shadow map: depth-only, sampled with hardware PCF comparison (see SampleShadow in
// NativeShadow.hlsli). t3/s3 -- confirmed free of the t0-t2/s0-s2 slots above
// (see GetOrCreateNativeMeshTextureDescriptorSet).
Texture2D                 g_shadowMap     : register(t3);
SamplerComparisonState    g_shadowSampler : register(s3);

// Runtime (screen-space) ambient occlusion -- DirectX 12's RuntimeAOTex, produced here by
// VulkanAmbientOcclusion (depth+normal prepass -> SSAO -> blur, all before this pass runs).
// t4/s4, the next free pair after the shadow map. Gated by g_frame.aoParams.x: when it is 0 the
// white dummy is bound and runtimeAo is 1.0, which is exactly pre-SSAO behaviour.
Texture2D<float4> g_runtimeAo        : register(t4);
SamplerState      g_runtimeAoSampler : register(s4);

struct PSInput
{
    float4 position : SV_POSITION;
    float3 normal   : NORMAL;
    float4 color    : COLOR0;
    float2 uv       : TEXCOORD0;
    float3 worldPos : TEXCOORD1;
    float3 worldN   : TEXCOORD2;
};

float4 PSMain(PSInput input) : SV_TARGET
{
    float3 n = normalize(input.worldN);

    // Mirrors DX12's DeferredLighting_PS.hlsl: rawAo = saturate(materialAo * runtimeAo).
    // runtimeAo is now real on this path too (VulkanAmbientOcclusion, generated earlier in the
    // frame), looked up by screen position rather than UV because it is a screen-space term.
    // SV_POSITION.xy is already in top-left-origin framebuffer coordinates -- the viewport's
    // negative height applies the same flip to this pass and to the AO chain -- so dividing by the
    // render resolution lands on the matching AO texel.
    float materialAo = g_occlusion.Sample(g_occlusionSampler, input.uv).r;
    float runtimeAo = 1.0f;
    // aoParams.x = 2: the AO image also carries the GTAO bent normal (H4c); the ambient looks up along it.
    float3 ambientN = n;
    if (g_frame.aoParams.x > 0.5f) {
        float2 aoUv = input.position.xy * g_frame.aoParams.yz;
        const float4 aoSample = g_runtimeAo.Sample(g_runtimeAoSampler, aoUv);
        runtimeAo = aoSample.r;
        if (g_frame.aoParams.x > 1.5f) {
            ambientN = DecodeAoBentNormal(aoSample, n);
        }
    }
    float ao = NativeResolveAo(materialAo, runtimeAo);

    float4 texSample = g_albedo.Sample(g_sampler, input.uv);

    // Cut-out geometry -- fences, foliage cards, grilles, hair cards on skinned characters -- stores
    // its silhouette in the albedo alpha and has no material flag anywhere in this renderer to
    // announce itself. Without this clip the whole quad is drawn and paints over what is behind it.
    //
    // Only the sampled alpha is tested, never baseColor.a, so an opaque material tinted with a low
    // alpha is left alone. A mesh without an albedo gets the 1x1 white dummy image the device binds
    // as a fallback, whose alpha is 1.0, so the test never fires for it.
    //
    // Same fixed 0.5 cutoff as the DirectX 11 (static and skinned share one PS) and OpenGL native
    // shaders. The skinned Vulkan shader lacked it until 20261017-todo065 moved PSMain here. A
    // per-material alpha mode and cutoff would need alphaMode and alphaCutoff threaded from the
    // asset loader through SurfaceMaterial and RhiBackendMeshDrawDesc -- a separate, larger change.
    if (texSample.a < 0.5f) {
        discard;
    }

    // Only the direct-light term is shadowed, never ambient (see NativeShadeSurface). SampleShadow
    // early-outs to 1.0 when shadowParams.w == 0 (shadows disabled or unavailable this frame).
    float shadowTerm = SampleShadow(g_shadowMap, g_shadowSampler, input.worldPos, n, g_frame.lightViewProjection, g_frame.shadowParams);

    // Prefers the real environment cube once one is bound, otherwise the analytic hemisphere.
    bool ambientEnabled = g_frame.cameraPosFlags.w > 0.5f;
    float3 ambientRadiance = (g_frame.lightColor.w > 0.5f)
        ? g_ambientCube.Sample(g_ambientSampler, ambientN).rgb
        : NativeHemisphereAmbient(ambientN);

    float4 surface = input.color * texSample;
    float3 lit = NativeShadePixel(surface.rgb, g_mesh.materialParams.x, g_mesh.emissiveRoughness.w,
                                  g_mesh.emissiveRoughness.rgb, n, input.worldPos, g_frame.cameraPosFlags.xyz,
                                  g_frame.lightDirIntensity.xyz, g_frame.lightColor.rgb, g_frame.lightDirIntensity.w,
                                  shadowTerm, ao, ambientEnabled, ambientRadiance,
                                  g_frame.postParams.x > 0.5f, g_frame.aoParams.w);
    return float4(lit, surface.a);
}
