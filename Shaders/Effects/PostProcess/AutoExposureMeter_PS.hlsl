// AutoExposureMeter_PS.hlsl -- scene luminance meter for the automatic exposure (AutoExposure).
//
// Drawn as a full-screen triangle over a small R32G32_FLOAT target (AutoExposure::GRID^2).
// Each output pixel covers one tile of the HDR SceneColor and writes
//   r: sum over its samples of log(delta + L), L = Rec.709 luminance,
//   g: number of samples taken.
// The CPU reads the grid back and forms the log-average (geometric mean) luminance
// exp(sum r / sum g) - delta of Reinhard et al. 2002 ("Photographic Tone Reproduction for
// Digital Images", eq. 1), the key value UE's eye adaptation also meters.
//
// The tile is sampled on a fixed grid of Load()s (no filtering, no mips), so very small
// highlights may be missed; the log average is dominated by the large areas anyway.
// Non-finite or negative values are skipped, so one bad pixel cannot turn the mean into NaN.

Texture2D SourceTex : register(t0);

cbuffer AutoExposureCB : register(b0)
{
    row_major float4x4 u_unused0; // camera-CB layout padding, unused by this pass
    row_major float4x4 u_unused1; // camera-CB layout padding, unused by this pass
    float4 u_meterParams;         // x: grid size (tiles per axis), y: samples per tile axis
}

struct PSInput
{
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
};

static const float LOG_DELTA = 1.0e-4;
static const float MAX_LUMINANCE = 65504.0; // R16F maximum

float2 PSMain(PSInput input) : SV_TARGET
{
    uint width = 0;
    uint height = 0;
    SourceTex.GetDimensions(width, height);

    const float grid = max(u_meterParams.x, 1.0);
    const uint steps = (uint)max(u_meterParams.y, 1.0);
    const uint2 tile = (uint2)input.pos.xy;

    // Tile bounds in source texels; integer maths so every source pixel belongs to one tile.
    const uint x0 = (uint)((float)tile.x * (float)width / grid);
    const uint x1 = (uint)((float)(tile.x + 1) * (float)width / grid);
    const uint y0 = (uint)((float)tile.y * (float)height / grid);
    const uint y1 = (uint)((float)(tile.y + 1) * (float)height / grid);
    if (x1 <= x0 || y1 <= y0) {
        return float2(0.0, 0.0);
    }

    float sumLog = 0.0;
    float count = 0.0;
    [loop]
    for (uint j = 0; j < steps; ++j) {
        const uint y = y0 + ((y1 - y0) * (2 * j + 1)) / (2 * steps);
        [loop]
        for (uint i = 0; i < steps; ++i) {
            const uint x = x0 + ((x1 - x0) * (2 * i + 1)) / (2 * steps);
            const float3 c = SourceTex.Load(int3(x, y, 0)).rgb;
            const float lum = dot(c, float3(0.2126, 0.7152, 0.0722));
            // lum >= 0 is false for NaN; the upper test drops +inf.
            if (lum >= 0.0 && lum <= MAX_LUMINANCE) {
                sumLog += log(LOG_DELTA + lum);
                count += 1.0;
            }
        }
    }
    return float2(sumLog, count);
}
