// FireworkSprite_PS.hlsl
// Emission of one firework star (FireworkSprite_VS), added into SceneColor (ONE / ONE). A Gaussian head of
// radius 1 plus a tail that fades linearly over the streak behind it. Falloff constants are by eye. The
// emission is HDR (spriteGain ~30), so the Gaussian is also windowed to reach 0 at the quad edge; without the
// window the tone-mapped tails fill the whole quad and the stars read as squares.

struct PSInput
{
    float4 svPosition : SV_POSITION;
    float2 corner     : TEXCOORD0;
    float3 emission   : TEXCOORD1;
    float stretch     : TEXCOORD2;
};

float4 PSMain(PSInput input) : SV_TARGET
{
    // Distance to the segment from the head (x = 0) back to the tail end (x = -stretch).
    const float along = clamp(input.corner.x, -input.stretch, 0.0f);
    const float2 d = float2(input.corner.x - along, input.corner.y);
    const float r2 = dot(d, d);
    const float tail = input.stretch > 0.0f ? 1.0f + along / max(input.stretch, 1e-4f) : 1.0f;
    const float window = saturate(1.0f - r2);
    const float glow = exp(-12.0f * r2) * window * window * tail;
    if (glow < 1e-3f) {
        discard;
    }
    return float4(input.emission * glow, 0.0f);
}
