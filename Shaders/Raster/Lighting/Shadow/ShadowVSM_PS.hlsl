// ShadowVSM_PS.hlsl
// Writes Variance Shadow Map moments into an R16G16B16A16_UNORM target.
// Depth comes from SV_POSITION.z which is the clip-space depth in [0,1].
//
// Layered VSM (Lauritzen & McCool, GI 2008), u_vsmParams.w = 1: the depth range is split into two
// layers, [0, 0.5] in xy and [0.5, 1] in zw, and each layer stores the moments of the depth warped
// into its own [0,1] (saturate((d - lo) / (hi - lo))). A caster outside a layer clamps to 0 or 1
// there, so a receiver tested in its own layer only bleeds against casters inside that layer.
// u_vsmParams.w = 0: plain VSM, (d, d^2) in xy and zw unused.

#include "Shared/Common/LightCB.hlsli"

struct PSInput
{
    float4 pos : SV_POSITION;
};

float4 PS_ShadowVSM(PSInput i) : SV_TARGET
{
    float d = i.pos.z;
    if (u_vsmParams.w < 0.5) {
        return float4(d, d * d, 0.0, 0.0);
    }
    float d0 = saturate(d * 2.0);
    float d1 = saturate(d * 2.0 - 1.0);
    return float4(d0, d0 * d0, d1, d1 * d1);
}
