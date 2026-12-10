#include "Effects/Sky/Skybox/Skybox_Common.hlsli"

TextureCube SkyboxTex : register(t0);
SamplerState LinearWrap : register(s0);

float4 PSMain(PSInput i) : SV_TARGET
{
    float3 sampleDir = normalize(i.dir);
    float3 color = ApplySkyGradient(SkyboxTex.Sample(LinearWrap, sampleDir).rgb, sampleDir);
    const float4 moon = SkyMoonDisc(sampleDir);
    color += SkyStarField(sampleDir) * (1.0f - moon.a) + moon.rgb;
    color = ApplyDirectionalLightMarker(color, sampleDir, 0.35, 0.5, 6.0, false);

    return float4(color, 1.0);
}
