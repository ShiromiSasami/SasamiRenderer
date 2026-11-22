// Ray-marched particle volume (wind fire + smoke), ParticleVolumeRenderPass.
// Cell float4 = (smokeDensity, soot 0..1, flameDensity, flameAge 0..1), splatted on the CPU by
// ParticleSplatGrid. Smoke scatters sunlight (Beer-Lambert, short self-shadow march, Henyey-Greenstein
// phase as in SmokeVolume_PS). Flames emit blackbody light coloured by temperature (Nguyen, Fedkiw &
// Jensen 2002) using the same Tanner Helland fit as FlameColor.cpp. Every step integrates its constant
// source analytically: (S - S e^(-sigma_t d)) / sigma_t (Hillaire 2015, "Physically Based and Unified
// Volumetric Rendering in Frostbite", slide 28). The march itself lives in ParticleVolumeMarch.hlsli,
// shared with the temporal accumulation compute path.

#include "Fluid/ParticleVolumeMarch.hlsli"

struct PSInput
{
    float4 position : SV_POSITION;
    float2 uv       : TEXCOORD0;
};

float4 PSMain(PSInput input) : SV_Target0
{
    float depth;
    return MarchParticleVolume(input.uv, input.position.xy, depth);
}
