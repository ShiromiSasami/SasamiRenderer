// GaussianSplat_PS.hlsl
// One Gaussian of GaussianSplat_VS: alpha = opacity * exp(-|d|^2 / 2) with d in sigma units, clamped at 0.99
// and dropped below 1/255 like the reference renderer. Blended with the over operator (src alpha,
// 1 - src alpha) into SceneColor, back to front.

struct PSInput
{
    float4 svPosition : SV_POSITION;
    float2 local      : TEXCOORD0;
    float4 color      : TEXCOORD1;
};

float4 PSMain(PSInput input) : SV_TARGET
{
    const float alpha = min(0.99f, input.color.a * exp(-0.5f * dot(input.local, input.local)));
    if (alpha < 1.0f / 255.0f) {
        discard;
    }
    return float4(input.color.rgb, alpha);
}
