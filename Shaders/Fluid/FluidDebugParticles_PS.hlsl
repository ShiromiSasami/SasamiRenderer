//
// FluidDebugParticles_PS.hlsl
// Flat colour with a fixed key light, so the spheres read as round without depending on the
// scene's lights. Writes HDR SceneColor before tone mapping.
//

struct PSInput
{
    float4 svPosition  : SV_POSITION;
    float3 worldNormal : TEXCOORD0;
    float3 color       : TEXCOORD1;
};

float4 PSMain(PSInput input) : SV_TARGET
{
    float3 n = normalize(input.worldNormal);
    float3 l = normalize(float3(0.4f, 1.0f, 0.3f));
    float shade = 0.35f + 0.65f * saturate(dot(n, l));
    return float4(input.color * shade, 1.0f);
}
