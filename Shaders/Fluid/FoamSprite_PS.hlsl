// FoamSprite_PS.hlsl
// One whitewater grain, after Akinci, Dippel, Akinci & Teschner 2013 ("Screen Space Foam Rendering"):
//   falloff f(x, b, n, m) = (1 - (x/b)^n)^m with x the distance from the sprite centre (0..1):
//     spray  f(x, 1, 1.5, 1), foam f(x, 1, 2.25, 1), bubble 1 - f(x, 1, 2, 1) (a hollow ring).
// Lighting is ours: a sphere normal across the sprite, wrapped sun diffuse plus a sky term, a forward-scatter
// glow when looking towards the sun, and clump darkening by the grain's neighbour density (stands in for the
// paper's multi-radius foam SSAO). Output is premultiplied (colour * coverage).
// Fizz (seed >= 0, ours): a foam grain is drawn as a cluster of small bubbles instead of a soft disc: cells of
// a Worley (1996) F2 - F1 noise give bright film walls between clear interiors (the look of the Voronoi foams of
// Busaryev et al. 2012). Each cell has its own pop time; as the grain ages its cells pop one by one, flash
// just before they go and leave holes, so the clump breaks into lace and vanishes. Bubbles get a rim highlight
// and a sparkle point. Cell count, pop curve and flash are by eye.
// Water drops (fizz, spray): a clear water sphere instead of a white ball. The view ray is refracted into the
// sphere and out again (IOR 1.33, Snell at both interfaces of a unit sphere), so the drop shows the sky upside
// down like a ball lens; Schlick Fresnel (F0 0.02) mixes in the reflected sky, and the sun adds a mirror
// highlight plus a forward glint where the exit ray points at it. The scene behind (sea, rocks) is not
// refracted: there is no backdrop copy with the sea in it at this point, so the sky cubemap stands in for it.
// Air bubbles (fizz): the same reflected sky at a Fresnel rim around a clear interior.
// Thickness composite (world[0].x = 1, stage 4b-2b-2): PSThickness writes each foam grain's coverage into an
// additive R16F target first (Akinci et al. 2013 sum the foam thickness the same way); PSMain then reads the sum T
// at its pixel and gives the foam layer the opacity C(T) of a normalised sigmoid, split among the grains by their
// own coverage. Thin foam fades out, overlapping foam goes solid. The sigmoid form follows the paper; k, t0, the
// normalisation and the split are ours.

#include "Effects/Sky/ProceduralSky/ProceduralSky.hlsli"

cbuffer CameraCB : register(b0)
{
    row_major float4x4 viewProj;
    row_major float4x4 world;   // world[0] = (thickness composite 0/1, sharpness k, midpoint t0, 0)
    float4 extra0;   // xyz camera position, w = 1 when the skybox cubemap is bound at t2
    float4 extra1;   // xyz sun direction (light to surface), w sun intensity
    float4 extra2;   // rgb sun colour
};

TextureCube SkyTex : register(t2);
SamplerState SkySampler : register(s0);
Texture2D<float> FoamThickness : register(t3);

static const float kWaterEta = 1.0f / 1.33f;
static const float kWaterF0 = 0.02f;

struct PSInput
{
    float4 svPosition : SV_POSITION;
    float2 corner     : TEXCOORD0;
    float3 grain      : TEXCOORD1;   // kind, opacity, density
    float3 right      : TEXCOORD2;
    float3 up         : TEXCOORD3;
    float3 toCamera   : TEXCOORD4;
    float2 seedAge    : TEXCOORD5;
    float stuck       : TEXCOORD6;   // 1 = clinging to a rock; then right x up = rock normal
    float stretch     : TEXCOORD7;   // motion smear (FoamSprite_VS): corner.x spans +-(1 + stretch)
};

float Hash21(float2 p)
{
    p = frac(p * float2(123.34f, 456.21f));
    p += dot(p, p + 45.32f);
    return frac(p.x * p.y);
}

float2 Hash22(float2 p)
{
    const float a = Hash21(p);
    return float2(a, Hash21(p + a + 17.0f));
}

static const float kFizzCells = 4.5f;   // cells across a grain's diameter / 2

// Bubble clump: x = film wall brightness, y = coverage (0 where a cell has popped), z = flash.
float3 FizzCells(float2 uv, float seed, float age)
{
    const float2 q = uv * kFizzCells + seed * 91.7f;
    const float2 cell = floor(q);
    float f1 = 8.0f;
    float f2 = 8.0f;
    float2 nearest = cell;
    [unroll] for (int y = -1; y <= 1; ++y) {
        [unroll] for (int x = -1; x <= 1; ++x) {
            const float2 c = cell + float2(x, y);
            const float d = length(c + Hash22(c) - q);
            if (d < f1) {
                f2 = f1;
                f1 = d;
                nearest = c;
            } else if (d < f2) {
                f2 = d;
            }
        }
    }
    const float wall = 1.0f - smoothstep(0.0f, 0.22f, f2 - f1);
    // Pop time of this cell, spread over the grain's life; outer cells go first.
    const float popAt = 0.15f + 0.8f * Hash21(nearest + seed * 13.1f) * (1.0f - 0.35f * saturate(length(uv)));
    // Outline follows whole cells (a cell is in the clump when its centre is), so the clump edge is bubbly,
    // not a circle.
    const float2 centreUv = (nearest + Hash22(nearest) - seed * 91.7f) / kFizzCells;
    const float inside = 1.0f - smoothstep(0.78f, 0.9f, length(centreUv));
    const float alive = inside * (1.0f - smoothstep(popAt, popAt + 0.03f, age));
    const float flash = smoothstep(popAt - 0.06f, popAt, age) * alive;
    // Cell interior: a milky bubble, brighter toward its rim so each cell reads round rather than flat.
    const float interior = 0.55f + 0.35f * smoothstep(0.1f, 0.45f, f1);
    return float3(wall, alive * max(wall, interior), flash);
}

float Falloff(float x, float b, float n, float m)
{
    return pow(saturate(1.0f - pow(saturate(x / b), n)), m);
}

float3 SkyRadiance(float3 dir, float3 toLight)
{
    if (extra0.w > 0.5f) {
        return SkyTex.SampleLevel(SkySampler, dir, 0.0f).rgb;
    }
    return ComputeSkyColor(dir, toLight, extra2.rgb, extra1.w);
}

// What a drop sees: the sky above the horizon; below it the cubemap is near black, which made the drops look
// like steel balls, so the sea is approximated as the mirrored sky at a fixed 35% reflectance with a teal tint
// (by eye, not the OceanSurface shading). Blended over a narrow band so the horizon line stays soft.
float3 EnvironmentRadiance(float3 dir, float3 toLight)
{
    const float3 sky = SkyRadiance(dir, toLight);
    if (dir.y >= 0.02f) {
        return sky;
    }
    const float3 mirrored = float3(dir.x, abs(dir.y), dir.z);
    const float3 sea = SkyRadiance(mirrored, toLight) * float3(0.17f, 0.32f, 0.30f);
    return lerp(sea, sky, saturate((dir.y + 0.02f) / 0.04f));
}

// Clear water drop (kind 0) or air bubble (kind 2) on a unit sphere facing the camera. Premultiplied.
float4 ShadeWaterSphere(PSInput input, int kind, float x)
{
    const float2 c = input.corner;
    const float z = sqrt(saturate(1.0f - dot(c, c)));
    const float3 n = normalize(input.right * c.x + input.up * c.y + input.toCamera * z);
    const float3 v = -input.toCamera;
    const float3 toLight = -normalize(extra1.xyz);
    const float3 sun = extra2.rgb * extra1.w;
    const float cosView = saturate(dot(n, input.toCamera));
    const float fresnel = kWaterF0 + (1.0f - kWaterF0) * pow(1.0f - cosView, 5.0f);
    const float3 reflectDir = reflect(v, n);
    const float3 reflected = EnvironmentRadiance(reflectDir, toLight);
    const float mirror = pow(saturate(dot(reflectDir, toLight)), 900.0f) * 40.0f;
    // About one pixel of antialiasing at the disc edge.
    const float edge = saturate((1.0f - x) / max(fwidth(x), 1e-4f));
    const float opacity = saturate(input.grain.y);
    if (kind == 0) {
        // In through n, across the sphere (chord length -2 dot(n, t)), out through the exit normal.
        const float3 inside = refract(v, n, kWaterEta);
        const float3 exitPoint = n + inside * (-2.0f * dot(n, inside));
        float3 outDir = refract(inside, -exitPoint, 1.33f);
        if (dot(outDir, outDir) < 1e-6f) {
            outDir = reflect(inside, -exitPoint);   // total internal reflection
        }
        outDir = normalize(outDir);
        const float3 transmitted = EnvironmentRadiance(outDir, toLight) * float3(0.92f, 0.97f, 0.98f);
        const float glint = pow(saturate(dot(outDir, toLight)), 300.0f) * 25.0f;
        const float3 color = lerp(transmitted, reflected, fresnel) + sun * (mirror * fresnel + glint * (1.0f - fresnel));
        const float alpha = edge * opacity;
        return float4(color * alpha, alpha);
    }
    // Air bubble seen from the water: clear inside, a sky-lit rim.
    const float rim = saturate(fresnel * 2.5f + 0.06f);
    const float alpha = edge * opacity * saturate(rim + 0.1f);
    const float3 color = reflected * rim + sun * mirror * fresnel;
    return float4(color * edge * opacity, alpha);
}

// Thin water film of a drop clinging to a rock (fizz, 4b-3c). Shape in sprite space (y = up the slope):
// a round head near the top, a tail running down that narrows to a bead at the tip, ragged by per-grain value
// noise. Look of a wet surface after Lekner & Dorf 1988 / Jensen et al. 1999: water darkens the rock under it
// (light trapped by total internal reflection in the film), plus a Fresnel sky reflection and a sun glint off
// the film surface, whose normal leans with the film's thickness gradient. Darkening 0.32, tilt 0.6, the broad
// sheen lobe and the shape constants are by eye. Premultiplied: alpha is how much of the rock colour is taken away.
float4 ShadeWetFilm(PSInput input)
{
    const float2 c = input.corner;
    const float seed = input.seedAge.x;
    const float age = input.seedAge.y;
    // Ragged edge: value noise along the run, different per grain.
    const float wobble = 1.0f + 0.22f * (Hash21(float2(floor(c.y * 5.0f), seed * 37.0f)) - 0.5f)
                              + 0.12f * (Hash21(float2(floor(c.y * 11.0f), seed * 53.0f)) - 0.5f);
    const float2 headCentre = float2(0.0f, 0.4f);
    const float headRadius = 0.58f * wobble;
    const float2 headOffset = (c - headCentre) / headRadius;
    const float head = 1.0f - dot(headOffset, headOffset);
    // Tail: half-width shrinks from the head down to the tip, then a bead that grows as the run gets older.
    const float along = saturate((headCentre.y - c.y) / (headCentre.y + 0.85f));
    const float tailHalf = headRadius * (1.0f - along) * (1.0f - 0.5f * along) + 1e-3f;
    const float tailX = c.x / tailHalf;
    const float tail = c.y < headCentre.y ? (1.0f - tailX * tailX) * (1.0f - along * along) : -1.0f;
    const float2 beadOffset = (c - float2(0.0f, -0.82f)) / (0.12f + 0.1f * age);
    const float bead = 1.0f - dot(beadOffset, beadOffset);
    const float thickness = max(max(head, tail), bead * 0.8f);
    if (thickness <= 0.0f) {
        discard;
    }
    // Film normal: leans away from the thickest point (the dome of each part).
    float2 lean = head >= tail && head >= bead ? headOffset : (bead > tail ? beadOffset : float2(tailX, 0.0f));
    lean *= 0.6f * saturate(1.2f - thickness);
    const float3 n = normalize(cross(input.right, input.up));
    const float3 filmN = normalize(n + input.right * lean.x + input.up * lean.y);
    const float3 v = -input.toCamera;
    const float3 toLight = -normalize(extra1.xyz);
    const float3 sun = extra2.rgb * extra1.w;
    const float cosView = saturate(dot(filmN, input.toCamera));
    const float fresnel = kWaterF0 + (1.0f - kWaterF0) * pow(1.0f - cosView, 5.0f);
    const float3 reflectDir = reflect(v, filmN);
    const float3 reflected = EnvironmentRadiance(reflectDir, toLight) * fresnel;
    const float sunDot = saturate(dot(reflectDir, toLight));
    const float glint = (pow(sunDot, 600.0f) * 30.0f + pow(sunDot, 40.0f) * 1.5f) * (0.3f + fresnel);
    // Soft edge over ~a pixel of thickness; the film thins out (dries) over the cling time.
    const float edge = saturate(thickness / max(fwidth(thickness) * 1.5f, 1e-4f));
    const float opacity = saturate(input.grain.y) * edge;
    const float darken = 0.32f * opacity;
    return float4((reflected + sun * glint) * opacity, darken);
}

// Coverage of a foam grain (kind 1, not clinging), else 0. Shared by PSMain and PSThickness so the summed
// thickness matches what is drawn.
float FoamCoverage(PSInput input, float x, out float3 fizzCells)
{
    fizzCells = float3(0.0f, 1.0f, 0.0f);
    float coverage = Falloff(x, 1.0f, 2.25f, 1.0f);
    if (input.seedAge.x >= 0.0f) {
        fizzCells = FizzCells(input.corner, input.seedAge.x, input.seedAge.y);
        // The cells carry the outline; only a soft fade at the very edge of the quad is kept.
        coverage = fizzCells.y * Falloff(x, 1.0f, 8.0f, 1.0f);
    }
    return coverage * saturate(input.grain.y);
}

float ThicknessSigmoid(float t)
{
    return 1.0f / (1.0f + exp(-world[0].y * (t - world[0].z)));
}

// Opacity of the foam layer for summed coverage t: 0 at t = 0, toward 1 for thick foam.
float FoamLayerOpacity(float t)
{
    const float s0 = ThicknessSigmoid(0.0f);
    return saturate((ThicknessSigmoid(t) - s0) / max(1.0f - s0, 1e-4f));
}

float PSThickness(PSInput input) : SV_Target0
{
    const float x = length(input.corner);
    if (x >= 1.0f || int(input.grain.x + 0.5f) != 1 || input.stuck > 0.5f) {
        discard;
    }
    float3 fizzCells;
    const float coverage = FoamCoverage(input, x, fizzCells);
    if (coverage <= 1e-3f) {
        discard;
    }
    return coverage;
}

float4 PSMain(PSInput input) : SV_Target0
{
    // Motion-blurred drop: fold the capsule back onto the disc (the drop at some instant of the shutter) and
    // spread its coverage over the smear, so a fast drop reads as a faint streak (box shutter).
    if (input.stretch > 0.0f) {
        input.corner.x = sign(input.corner.x) * max(abs(input.corner.x) - input.stretch, 0.0f);
        input.grain.y /= 1.0f + input.stretch;
    }
    if (input.stuck > 0.5f && input.seedAge.x >= 0.0f && int(input.grain.x + 0.5f) == 0) {
        return ShadeWetFilm(input);
    }
    const float x = length(input.corner);
    if (x >= 1.0f) {
        discard;
    }
    const int kind = int(input.grain.x + 0.5f);
    if (input.seedAge.x >= 0.0f && kind != 1) {
        return ShadeWaterSphere(input, kind, x);
    }
    const bool fizz = input.seedAge.x >= 0.0f;
    float3 fizzCells = float3(0.0f, 1.0f, 0.0f);
    float coverage;
    if (kind == 1) {
        coverage = FoamCoverage(input, x, fizzCells);
        if (world[0].x > 0.5f && input.stuck < 0.5f && coverage > 1e-3f) {
            // This grain's share of the layer opacity. T >= coverage here (the thickness pass drew this grain).
            const float t = max(FoamThickness.Load(int3(int2(input.svPosition.xy), 0)), coverage);
            coverage = FoamLayerOpacity(t) * coverage / t;
        }
    } else if (kind == 0) {
        coverage = Falloff(x, 1.0f, 1.5f, 1.0f) * saturate(input.grain.y);
    } else {
        // Bubble: a thin bright shell, clear in the middle. Cut at the rim so the ring does not reach the edge.
        coverage = (1.0f - Falloff(x, 1.0f, 2.0f, 1.0f)) * Falloff(x, 1.0f, 8.0f, 1.0f) * 1.6f * saturate(input.grain.y);
    }
    if (coverage <= 1e-3f) {
        discard;
    }

    // Sphere normal across the sprite; flat foam uses a dome over the water plane instead.
    const float2 c = input.corner;
    const float z = sqrt(saturate(1.0f - dot(c, c)));
    const float3 facing = kind == 1 ? float3(0.0f, 1.0f, 0.0f) : input.toCamera;
    const float3 n = normalize(input.right * c.x + input.up * c.y + facing * (z + 0.5f));

    const float3 toLight = -normalize(extra1.xyz);
    const float3 sun = extra2.rgb * extra1.w;
    // Foam is a dense scatterer: wrapped diffuse keeps the shadowed side grey rather than black.
    const float wrap = saturate((dot(n, toLight) + 0.5f) / 1.5f);
    const float3 sky = ComputeSkyColor(float3(0.0f, 1.0f, 0.0f), toLight, extra2.rgb, extra1.w);
    const float towardsSun = pow(saturate(dot(-input.toCamera, toLight)), 6.0f);
    // Foam is near-white and bright in the sun; the sky fills the shadowed side.
    float3 lit = sun * (0.55f * wrap + 0.6f * towardsSun) + sky * 0.45f;
    // Clump darkening: inner grains of a dense foam clump get less light (foam SSAO stand-in). Spray is a
    // cloud of separate droplets lit through, so it keeps full light.
    if (kind == 1) {
        lit *= lerp(1.0f, 0.55f, saturate(input.grain.z));
    } else if (kind == 0) {
        lit *= 1.4f;
    }
    float3 albedo = kind == 2 ? float3(0.80f, 0.92f, 0.97f) : float3(0.95f, 0.97f, 0.98f);
    if (fizz && kind == 1) {
        // Film walls catch the light; interiors are thin and lit less; a cell about to pop flashes.
        lit *= 0.75f + 0.5f * fizzCells.x + 2.5f * fizzCells.z;
    } else if (fizz && kind == 2) {
        // Bubble: a specular point on the upper side toward the sun.
        const float sparkle = pow(saturate(dot(n, normalize(toLight + input.toCamera))), 48.0f);
        lit += sun * sparkle * 3.0f;
    }
    return float4(albedo * lit * coverage, coverage);
}
