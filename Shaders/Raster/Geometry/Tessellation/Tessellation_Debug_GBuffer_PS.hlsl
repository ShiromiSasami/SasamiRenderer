// Tessellation_Debug_GBuffer_PS.hlsl
// GBuffer-output twin of Tessellation_Debug_PS for the deferred OpaqueGBuffer pass
// (RenderPipelineStateCache "TessellationGBufferDebug", DS = Tessellation_Debug_DS).
// The per-patch debug colour becomes the albedo of a plain metal-rough dielectric, so the
// deferred Lighting pass lights it like any other surface; GBufferAlbedo shows it unlit.

#include "Shared/Common/LightCB.hlsli"
#include "Raster/Geometry/OpaqueGBuffer/GBufferEncode.hlsli"

struct PSInput
{
    float4 position : SV_POSITION;
    float3 worldN   : NORMAL;
    float2 uv       : TEXCOORD0;
    float4 color    : COLOR0;
    float4 lightPos : TEXCOORD1;
    float3 worldPos : TEXCOORD2;
};

GBufferOutput PSMain(PSInput input, bool isFrontFace : SV_IsFrontFace)
{
    float3 patchColor = saturate(input.color.rgb);

    // Same back-face rule as EncodeGBuffer: the shading normal faces the viewer.
    float3 N = normalize(input.worldN);
    if (!isFrontFace) {
        N = -N;
    }

    GBufferOutput o;
    o.albedo           = float4(patchColor, 1.0);
    o.normal           = float4(N * 0.5 + 0.5, length(input.worldPos - u_cameraPos.xyz));
    o.material         = float4(0.5, 0.0, 1.0, 0.0);   // roughness, metallic, ao, reflection mask
    o.emissive         = float4(0.0, 0.0, 0.0, 0.0);   // alpha: horizon occlusion, 0 = none
    o.specularWorkflow = float4(0.04, 0.04, 0.04, 0.0); // selector 0 = metal-rough
    return o;
}
