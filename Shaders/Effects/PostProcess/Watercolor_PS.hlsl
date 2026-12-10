// Watercolor_PS.hlsl -- W1 watercolor stylization of the tone-mapped back buffer, one fullscreen draw.
//
// References (design only, no code copied):
//  - Bousseau, Kaplan, Thollot & Sillion, "Interactive watercolor rendering with temporal coherence
//    and abstraction", NPAR 2006: pigment density modulation, paper texture (granulation), edge
//    darkening from the image gradient.
//  - Montesdeoca, Seah, Rall & Benvenuti, "Art-directed watercolor stylization of 3D animations in
//    real-time", Computers & Graphics 65 (2017) / MNPR (MIT): density as C' = C^(1 + d), edge
//    darkening as extra density, depth-aware colour bleeding, substrate (paper) colour.
//
// Deviations (ours): one pass instead of MNPR's separable blurs -- the bleed is a 24-tap golden-angle
// disc, the edge term two 8-tap rings; the paper is procedural value-noise fBm, not a scanned paper
// texture; granulation uses the task's accumulation 1 + k a (1 - (0.2 h + 0.8)) with a = 1 - luma as
// the pigment amount, times 5 so the term spans 0..k a. All constants are look values.
//
// W2: hand tremor ("wobbling", Bousseau 2006 sec. 4: the image is looked up at a position offset by
// a paper-like noise, so straight edges waver as if traced by hand). Ours offsets by sums of
// low-frequency plane waves instead of the gradient of a scanned paper texture. Dry brush (MNPR
// dry-brush application): where the paper height lies under a threshold the pigment does not reach
// the sheet, so the paper colour shows through; the threshold grows toward edges (stroke borders).
// Both are skipped at 0, which leaves the W1 image.
//
// Kuwahara wash (W3): with a radius > 0 the disc bleed is replaced by a generalized Kuwahara filter
// (Papari, Petkov & Campisi, "Artistic edge and corner enhancing smoothing", IEEE TIP 2007: 8 sectors,
// mean weighted by 1 / (1 + s^q) of the sector deviation) with the polynomial sector weights of
// Kyprianidis et al., "Anisotropic Kuwahara filtering with polynomial weighting
// functions", TPCG 2010. It flattens areas into washes while keeping edges sharp. Ours is the
// isotropic variant in one pass (no structure tensor, so no stroke direction); the sector zero
// crossing pi/4 and the 2 px centre overlap are look values. The edge term still reads the input image.

Texture2D InputTex      : register(t0);
Texture2D SceneDepthTex : register(t11);
SamplerState LinearWrap : register(s0);

cbuffer WatercolorCB : register(b0)
{
    row_major float4x4 u_unused0; // camera-CB layout padding, unused by this pass
    row_major float4x4 u_unused1; // camera-CB layout padding, unused by this pass
    float4 u_wc0;                 // xy 1/size, z density, w edge darkening
    float4 u_wc1;                 // x edge width px, y granulation, z bleed mix, w bleed radius px
    float4 u_wc2;                 // x bleed depth step, y paper cell px, z paper shade
    float4 u_wc3;                 // rgb paper colour, w Kuwahara sharpness q
    float4 u_wc4;                 // W2: x wobble px, y wobble cell px, z dry brush 0..1; W3: w Kuwahara radius px (0 = off)
};

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

static const int   kBleedTaps   = 24;
static const int   kEdgeTaps    = 8;
static const float kGoldenAngle = 2.39996323f;
// W2 dry brush. Mean / sd of hDry were measured on a Python copy of PaperHeight + ValueNoise:
// re-measure them whenever the paper octaves change. The bare-share cap only happens to equal the sd.
static const float kDryHeightMean   = 0.500f;
static const float kDryHeightSd     = 0.127f;
static const float kDryMaxBareShare = 0.127f;
// W3 Kuwahara. The tap grid is at most (2 x 4 + 1)^2; a radius above 4 px spreads the same taps
// (spacing radius / 4 px). The full 25 x 25 grid at radius 12 took 29 ms in ToonApp (2026-12-06).
static const int   kKuwaharaSectors   = 8;
static const int   kKuwaharaMaxHalfTaps = 4;
static const float kKuwaharaMaxRadius = 12.0f;

float Luma(float3 c)
{
    return dot(c, float3(0.2126f, 0.7152f, 0.0722f));
}

// Clamped half a texel inside the image: the only static sampler wraps, and a bilinear tap on the
// border would mix in the opposite edge (it drew a dark frame around the image).
float3 SampleColor(float2 uv)
{
    const float2 halfTexel = 0.5f * u_wc0.xy;
    return InputTex.SampleLevel(LinearWrap, clamp(uv, halfTexel, 1.0f - halfTexel), 0).rgb;
}

// Reverse-Z device depth (near 1, far/sky 0). 1/d is proportional to view distance for an
// infinite far plane and close to it otherwise, so relative differences of d stand in for
// relative distance differences without camera parameters.
// The depth stays at render size, which is smaller than the output when render.upscale scale < 1,
// so the texel comes from the depth texture's own size rather than the output size.
float LoadDepth(float2 uv, float2 size)
{
    uint depthW, depthH;
    SceneDepthTex.GetDimensions(depthW, depthH);
    const float2 depthSize = float2(depthW, depthH);
    const int2 p = clamp(int2(uv * depthSize), int2(0, 0), int2(depthSize) - 1);
    return SceneDepthTex.Load(int3(p, 0)).r;
}

float Hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float ValueNoise(float2 p)
{
    const float2 i = floor(p);
    const float2 f = frac(p);
    const float2 u = f * f * (3.0f - 2.0f * f);
    const float a = Hash21(i);
    const float b = Hash21(i + float2(1.0f, 0.0f));
    const float c = Hash21(i + float2(0.0f, 1.0f));
    const float d = Hash21(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, u.x), lerp(c, d, u.x), u.y);
}

// Paper height in [0, 1]: three octaves of value noise, the finest at the cell size.
float PaperHeight(float2 pixel, float cellPx)
{
    const float2 p = pixel / max(cellPx, 0.5f);
    float h = 0.0f;
    h += 0.25f * ValueNoise(p);
    h += 0.50f * ValueNoise(p * 0.37f + 17.1f);
    h += 0.25f * ValueNoise(p * 0.11f + 41.7f);
    return h;
}

// W2 tremor offset in [-1, 1]^2: per axis three plane waves in fixed non-axis directions, wavelengths
// 2, 2.9 and 4.3 cells, amplitudes summing to 1. The value noise used first (smoothstep between
// random lattice values) put its whole change between two very different lattice values into the
// middle of one cell and kept the lattice axes, which showed as ~5 px steps on straight edges and
// blocky bands (ToonApp check 2026-11-24). The waves are smooth everywhere and have no lattice;
// the largest slope is about 2.5 x wobble / cell px per px (0.2 at wobble 4, cell 48).
float2 WobbleOffset(float2 pixel, float cellPx)
{
    const float2 p = pixel * (6.2831853f / cellPx);
    float2 o;
    o.x = 0.45f * sin(dot(p, float2(0.4472f, 0.8944f)) * 0.500f + 1.3f)
        + 0.35f * sin(dot(p, float2(-0.8321f, 0.5547f)) * 0.345f + 4.1f)
        + 0.20f * sin(dot(p, float2(0.9701f, -0.2425f)) * 0.233f + 2.7f);
    o.y = 0.45f * sin(dot(p, float2(-0.6f, 0.8f)) * 0.500f + 5.2f)
        + 0.35f * sin(dot(p, float2(0.7071f, 0.7071f)) * 0.345f + 0.6f)
        + 0.20f * sin(dot(p, float2(0.2425f, -0.9701f)) * 0.233f + 3.9f);
    return o;
}

float Square(float x)
{
    return x * x;
}

// W3 generalized Kuwahara (see the header). Sector k's weight is the square of the positive part of
// a polynomial that is 1 + zeta on the sector axis at the disc rim and crosses zero at +-pi/4 from it,
// so neighbouring sectors overlap and every pixel of the disc belongs to at least one sector (the
// sum is never 0). zeta = 2 / radius lets each sector reach 2 px behind the centre. The weights are
// normalized to sum to a gaussian (sigma 0.4 radius).
float3 KuwaharaColor(float2 uv, float radiusPx, float sharpness)
{
    const float radius = clamp(radiusPx, 2.0f, kKuwaharaMaxRadius);
    const int n = min(int(ceil(radius)), kKuwaharaMaxHalfTaps);
    const float tapPx = radius / float(n);
    const float zeta = 2.0f / radius;
    const float zeroCross = 0.7853982f;
    const float sinZero = sin(zeroCross);
    const float eta = (zeta + cos(zeroCross)) / (sinZero * sinZero);

    float4 sum[kKuwaharaSectors];   // rgb weighted colour, a weight
    float3 sumSq[kKuwaharaSectors];
    [unroll]
    for (int k = 0; k < kKuwaharaSectors; ++k) {
        sum[k] = 0.0f;
        sumSq[k] = 0.0f;
    }
    [loop]
    for (int y = -n; y <= n; ++y) {
        [loop]
        for (int x = -n; x <= n; ++x) {
            const float2 v = float2(x, y) / float(n);
            const float d2 = dot(v, v);
            if (d2 > 1.0f) {
                continue;
            }
            float w[kKuwaharaSectors];
            float vxx = zeta - eta * v.x * v.x;
            float vyy = zeta - eta * v.y * v.y;
            w[0] = Square(max(0.0f, v.y + vxx));
            w[2] = Square(max(0.0f, -v.x + vyy));
            w[4] = Square(max(0.0f, -v.y + vxx));
            w[6] = Square(max(0.0f, v.x + vyy));
            const float2 d = 0.70710678f * float2(v.x - v.y, v.x + v.y);   // rotated by 45 degrees
            vxx = zeta - eta * d.x * d.x;
            vyy = zeta - eta * d.y * d.y;
            w[1] = Square(max(0.0f, d.y + vxx));
            w[3] = Square(max(0.0f, -d.x + vyy));
            w[5] = Square(max(0.0f, -d.y + vxx));
            w[7] = Square(max(0.0f, d.x + vyy));
            float wSum = 0.0f;
            [unroll]
            for (int s = 0; s < kKuwaharaSectors; ++s) {
                wSum += w[s];
            }
            const float g = exp(-3.125f * d2) / max(wSum, 1e-6f);
            const float3 c = SampleColor(uv + float2(x, y) * tapPx * u_wc0.xy);
            [unroll]
            for (int s2 = 0; s2 < kKuwaharaSectors; ++s2) {
                const float wk = w[s2] * g;
                sum[s2] += float4(c * wk, wk);
                sumSq[s2] += c * c * wk;
            }
        }
    }

    // Papari 2007: sector means weighted by 1 / (1 + s^q), s the deviation in 8-bit units (square root
    // of the summed channel variances). s is capped at 200 so s^q stays finite up to q 16 (6.5e36),
    // and the weights are taken relative to the smoothest sector so the total cannot underflow to 0.
    float3 mean[kKuwaharaSectors];
    float spreadQ[kKuwaharaSectors];
    float spreadQMin = 1e38f;
    [unroll]
    for (int m = 0; m < kKuwaharaSectors; ++m) {
        // The centre tap has weight in every sector, so sum[m].a > 0.
        mean[m] = sum[m].rgb / sum[m].a;
        const float3 var = abs(sumSq[m] / sum[m].a - mean[m] * mean[m]);
        const float deviation = min(sqrt(var.r + var.g + var.b) * 255.0f, 200.0f);
        spreadQ[m] = pow(deviation, sharpness);
        spreadQMin = min(spreadQMin, spreadQ[m]);
    }
    float3 colour = 0.0f;
    float total = 0.0f;
    [unroll]
    for (int j = 0; j < kKuwaharaSectors; ++j) {
        const float a = (1.0f + spreadQMin) / (1.0f + spreadQ[j]);
        colour += mean[j] * a;
        total += a;
    }
    return colour / total;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    const float2 texel = u_wc0.xy;
    const float2 size = 1.0f / texel;
    float2 uv = input.uv;
    // --- W2 hand tremor: every colour and depth lookup below moves with the wobbled position, so
    // edges, bleeding and the edge darkening waver together (the paper itself stays put).
    // The amplitude is capped at 0.35 cell so the slope stays below 1 (about 0.86): a larger one
    // folds the image back on itself (doubled or mirrored edges).
    if (u_wc4.x > 0.0f) {
        const float cellPx = max(u_wc4.y, 1.0f);
        uv += WobbleOffset(input.pos.xy, cellPx) * min(u_wc4.x, 0.35f * cellPx) * texel;
    }
    const float3 base = SampleColor(uv);
    const float depth0 = LoadDepth(uv, size);

    float3 bled;
    if (u_wc4.w > 0.0f) {
        // --- W3 Kuwahara wash instead of the bleed: a disc blur over the filtered colour would
        // smear the edges the Kuwahara filter keeps, and only the centre tap would be filtered.
        bled = KuwaharaColor(uv, u_wc4.w, max(u_wc3.w, 1.0f));
    } else {
        // --- Colour bleeding: depth-aware disc blur. A tap may bleed onto this pixel unless it lies
        // behind it by more than the depth step, so near colours run out over far ones (soft
        // silhouettes) but the background never leaks into the foreground (Montesdeoca 2017).
        float3 bleedSum = base;
        float bleedWeight = 1.0f;
        const float radius = max(u_wc1.w, 0.0f);
        [loop]
        for (int i = 0; i < kBleedTaps; ++i) {
            const float t = (float(i) + 0.5f) / float(kBleedTaps);
            const float r = radius * sqrt(t);
            const float a = float(i) * kGoldenAngle;
            const float2 tapUv = uv + float2(cos(a), sin(a)) * r * texel;
            const float tapDepth = LoadDepth(tapUv, size);
            // Farther tap (smaller reverse-Z depth): rejected beyond the relative step.
            const float behind = (depth0 - tapDepth) / max(depth0, 1e-6f);
            const float accept = behind > u_wc2.x ? 0.0f : 1.0f;
            const float w = exp(-2.0f * t) * accept;   // gaussian in r (sigma ~ radius / 2)
            bleedSum += SampleColor(tapUv) * w;
            bleedWeight += w;
        }
        bled = lerp(base, bleedSum / bleedWeight, saturate(u_wc1.z));
    }

    // --- Edge strength: colour and depth differences on two rings (r and 2r), a cheap
    // stand-in for MNPR's blurred RGBD edge image.
    float edge = 0.0f;
    const float edgeRadius = max(u_wc1.x, 0.5f);
    [unroll]
    for (int ring = 1; ring <= 2; ++ring) {
        const float ringWeight = ring == 1 ? 1.0f : 0.5f;
        [unroll]
        for (int k = 0; k < kEdgeTaps; ++k) {
            const float a = (float(k) + 0.5f * float(ring - 1)) * (6.2831853f / float(kEdgeTaps));
            const float2 tapUv = uv + float2(cos(a), sin(a)) * edgeRadius * float(ring) * texel;
            const float3 c = SampleColor(tapUv);
            const float colourDiff = max(max(abs(c.r - base.r), abs(c.g - base.g)), abs(c.b - base.b));
            const float tapDepth = LoadDepth(tapUv, size);
            const float depthDiff = abs(tapDepth - depth0) / max(max(tapDepth, depth0), 1e-6f);
            edge += ringWeight * (colourDiff + saturate(depthDiff * 4.0f));
        }
    }
    edge = saturate(edge / (1.5f * float(kEdgeTaps)) * 2.0f);

    // --- Paper and granulation. Pigment settles in the valleys (low h), more so where there is
    // more pigment (darker colour).
    const float h = PaperHeight(input.pos.xy, u_wc2.y);
    const float pigment = 1.0f - Luma(bled);
    const float accumulation = 1.0f + u_wc1.y * pigment * (1.0f - (h * 0.2f + 0.8f)) * 5.0f;

    // --- Pigment density: C' = C^(1 + d). d = base density + edge darkening, scaled by settling.
    const float density = max((u_wc0.z + u_wc0.w * edge) * accumulation, 0.0f);
    float3 colour = pow(saturate(bled), 1.0f + density);

    // --- Paper base: transparent pigment over a tinted, slightly uneven sheet.
    const float paper = lerp(1.0f - u_wc2.z, 1.0f, h);
    const float3 sheet = u_wc3.rgb * paper;
    colour *= sheet;

    // --- W2 dry brush: the deepest valleys of a finer paper octave stay bare, mostly along edges.
    // hDry is close to normal with mean 0.500 and sd 0.127 (a Python copy of this noise over
    // 1264x681, paper cell 3 px; at cell 0.5 / 1 / 2 / 4-12 px the sd reads 0.118 / 0.114 / 0.135 /
    // 0.125-0.126, which moves the dry 0.5 share on full edges to 4.5-7.5%). It is
    // mapped through that normal CDF (tanh approximation) to u ~ uniform, and a pixel is bare where
    // u < dry * 0.127 * edge^3, so the bare share grows linearly with dry: on full edges
    // 2.8 / 6.4 / 9.9 / 13.5% at dry 0.25 / 0.5 / 0.75 / 1 (same Python copy), at edge 0.5 0.8 / 1.6%
    // at dry 0.5 / 1 (normal integral); not counted on screen. A bare pixel keeps 15% of the pigment, so the edge
    // darkening still reads as a broken line. History (ToonApp checks 2026-11-24): a threshold on
    // hDry of dry x (0.15 flat / 0.6 edge) passed the median and replaced every outline by a white
    // rim at dry 1; dry x lerp(0.04, 0.35, edge) fixed dry 1 but sat in the far tail below dry ~0.7
    // (dry 0.5 changed ~26 px of the frame).
    if (u_wc4.z > 0.0f) {
        const float hDry = ValueNoise(input.pos.xy / max(u_wc2.y * 0.5f, 0.5f) + 91.7f) * 0.5f + h * 0.5f;
        const float z = (hDry - kDryHeightMean) / kDryHeightSd;
        const float u = 0.5f + 0.5f * tanh(0.7978846f * (z + 0.044715f * z * z * z));
        const float share = saturate(u_wc4.z) * kDryMaxBareShare * edge * edge * edge;
        const float bare = 1.0f - smoothstep(share * 0.6f, share * 1.4f + 1e-5f, u);
        colour = lerp(colour, sheet, bare * 0.85f);
    }
    return float4(colour, 1.0f);
}
