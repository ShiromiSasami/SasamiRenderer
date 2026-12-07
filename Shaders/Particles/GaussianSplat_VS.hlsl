// GaussianSplat_VS.hlsl
// One 3D Gaussian (GaussianSplatRenderPass) per instance, 4 vertices per quad (triangle strip, no vertex buffer).
// The instance is order[SV_InstanceID] (back to front, CPU sort). The 3D covariance is projected to a 2D one in
// pixels with the Jacobian of NDC with respect to the world position (EWA splatting, Zwicker et al. 2001;
// Kerbl et al. 2023 eq. 5), taken straight from the row-major viewProj so no separate view matrix is needed:
// clip = [p, 1] viewProj, d(clip.x / clip.w) / dp = (col_x * w - clip.x * col_w) / w^2. 0.3 px^2 is added to the
// diagonal like the reference renderer (low-pass filter). The quad spans 3 sigma along the eigenvectors; the PS
// gets the corner in sigma units. The colour is the SH of the reference renderer (+0.5, clamped at 0),
// evaluated in the data frame (y flipped back, GaussianSplatCloud.h) and converted from sRGB to linear for the
// HDR SceneColor. CPU twin of the SH: EvaluateGaussianSplatSh.

cbuffer CameraCB : register(b0)
{
    row_major float4x4 viewProj;
    row_major float4x4 world;   // unused
    float4 extra0;              // viewport width, height, splat count, SH coefficients per channel
    float4 extra1;              // xyz camera position
    float4 extra2;              // x SH stride in uints
};

struct Splat
{
    float3 position;
    float opacity;
    float cov[6];   // xx xy xz yy yz zz
    float2 pad;
};

StructuredBuffer<Splat> splats : register(t0);
StructuredBuffer<uint> shHalves : register(t1);   // coefficient-major RGB halves, two per uint
StructuredBuffer<uint> order : register(t2);

struct PSInput
{
    float4 svPosition : SV_POSITION;
    float2 local      : TEXCOORD0;   // offset from the centre in sigma units
    float4 color      : TEXCOORD1;   // linear rgb, opacity
};

static const float2 kCorners[4] = { float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(-1.0f, 1.0f), float2(1.0f, 1.0f) };
static const float kExtentSigma = 3.0f;
static const float SH_C0 = 0.28209479177387814f;
static const float SH_C1 = 0.4886025119029199f;
static const float SH_C2[5] = { 1.0925484305920792f, -1.0925484305920792f, 0.31539156525252005f,
                                -1.0925484305920792f, 0.5462742152960396f };
static const float SH_C3[7] = { -0.5900435899266435f, 2.890611442640554f, -0.4570457994644658f,
                                0.3731763325901154f, -0.4570457994644658f, 1.445305721320277f,
                                -0.5900435899266435f };

float3 LoadSh(uint base, uint k)
{
    float3 c;
    [unroll]
    for (uint ch = 0; ch < 3; ++ch) {
        const uint h = k * 3 + ch;
        c[ch] = f16tof32(shHalves[base + h / 2] >> ((h & 1u) * 16u));
    }
    return c;
}

float3 EvaluateSh(uint splat, float3 dir)
{
    const uint coefficients = (uint)extra0.w;
    const uint base = splat * (uint)extra2.x;
    const float x = dir.x, y = -dir.y, z = dir.z;   // back to the data frame
    float3 result = SH_C0 * LoadSh(base, 0);
    if (coefficients > 1) {
        result += -SH_C1 * y * LoadSh(base, 1) + SH_C1 * z * LoadSh(base, 2) - SH_C1 * x * LoadSh(base, 3);
    }
    if (coefficients > 4) {
        const float xx = x * x, yy = y * y, zz = z * z, xy = x * y, yz = y * z, xz = x * z;
        result += SH_C2[0] * xy * LoadSh(base, 4) + SH_C2[1] * yz * LoadSh(base, 5)
                + SH_C2[2] * (2.0f * zz - xx - yy) * LoadSh(base, 6)
                + SH_C2[3] * xz * LoadSh(base, 7) + SH_C2[4] * (xx - yy) * LoadSh(base, 8);
        if (coefficients > 9) {
            result += SH_C3[0] * y * (3.0f * xx - yy) * LoadSh(base, 9) + SH_C3[1] * xy * z * LoadSh(base, 10)
                    + SH_C3[2] * y * (4.0f * zz - xx - yy) * LoadSh(base, 11)
                    + SH_C3[3] * z * (2.0f * zz - 3.0f * xx - 3.0f * yy) * LoadSh(base, 12)
                    + SH_C3[4] * x * (4.0f * zz - xx - yy) * LoadSh(base, 13)
                    + SH_C3[5] * z * (xx - yy) * LoadSh(base, 14)
                    + SH_C3[6] * x * (xx - 3.0f * yy) * LoadSh(base, 15);
        }
    }
    return max(result + 0.5f, 0.0f);
}

float3 SrgbToLinear(float3 c)
{
    return lerp(pow((c + 0.055f) / 1.055f, 2.4f), c / 12.92f, step(c, 0.04045f));
}

PSInput VSMain(uint vertexId : SV_VertexID, uint instanceId : SV_InstanceID)
{
    PSInput output;
    output.svPosition = float4(0.0f, 0.0f, 2.0f, 1.0f);   // outside the depth range: culled
    output.local = 0.0f;
    output.color = 0.0f;

    const uint index = order[instanceId];
    const Splat s = splats[index];
    const float4 clip = mul(float4(s.position, 1.0f), viewProj);
    // Behind the camera, or well outside the view (1.3 like the reference renderer).
    if (clip.w <= 1e-4f || any(abs(clip.xy) > 1.3f * clip.w)) {
        return output;
    }

    const float2 halfSize = 0.5f * extra0.xy;
    const float3 colX = float3(viewProj[0].x, viewProj[1].x, viewProj[2].x);
    const float3 colY = float3(viewProj[0].y, viewProj[1].y, viewProj[2].y);
    const float3 colW = float3(viewProj[0].w, viewProj[1].w, viewProj[2].w);
    const float invW2 = 1.0f / (clip.w * clip.w);
    const float3 jx = (colX * clip.w - clip.x * colW) * invW2 * halfSize.x;
    const float3 jy = (colY * clip.w - clip.y * colW) * invW2 * halfSize.y;
    const float3x3 sigma = float3x3(s.cov[0], s.cov[1], s.cov[2],
                                    s.cov[1], s.cov[3], s.cov[4],
                                    s.cov[2], s.cov[4], s.cov[5]);
    const float3 sx = mul(sigma, jx);
    const float a = dot(jx, sx) + 0.3f;
    const float b = dot(jy, sx);
    const float c = dot(jy, mul(sigma, jy)) + 0.3f;

    // Eigen decomposition of [[a, b], [b, c]].
    const float mid = 0.5f * (a + c);
    const float radius = length(float2(0.5f * (a - c), b));
    const float lambda1 = mid + radius;
    // det / lambda1 instead of mid - radius: the subtraction cancels to 0 for long thin splats (a >> c).
    const float lambda2 = max((a * c - b * b) / lambda1, 0.1f);
    float2 v1 = abs(b) > 1e-8f ? normalize(float2(b, lambda1 - a)) : (a >= c ? float2(1.0f, 0.0f) : float2(0.0f, 1.0f));
    const float2 v2 = float2(-v1.y, v1.x);

    const float2 corner = kCorners[vertexId & 3u] * kExtentSigma;
    const float2 offsetPixels = corner.x * sqrt(lambda1) * v1 + corner.y * sqrt(lambda2) * v2;
    output.svPosition = float4(clip.xy + offsetPixels / halfSize * clip.w, clip.z, clip.w);
    output.local = corner;
    const float3 dir = normalize(s.position - extra1.xyz);
    output.color = float4(SrgbToLinear(EvaluateSh(index, dir)), s.opacity);
    return output;
}
