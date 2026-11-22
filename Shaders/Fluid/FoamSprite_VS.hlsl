// FoamSprite_VS.hlsl
// Expands one whitewater grain quad (FoamSpriteRenderPass) to face the camera. Vertex layout:
//   position = grain centre, normal = (corner x, corner y, radius), color = (kind, opacity, density),
//   uv = (seed, age) with seed < 0 when fizz is off; age + 2 marks a grain clinging to a rock,
//   rockNormal = its octahedral rock normal (SurfFoamSprites::PackRockNormal) when clinging.
// Since 4b-3d the quad corner comes from SV_VertexID (indices are 4 * grain + corner) and normal.xy plus
// rockNormal (when not clinging) hold the drop's shutter motion (velocity * 1/60 s, 0 for everything else).
// Motion blur: the quad is stretched along the motion projected on the sprite plane into a capsule
// (velocity-aligned billboards, as in the stretched-billboard mode of engine particle systems); the PS maps
// the capsule back to the disc and thins the alpha by the smear length.
// A clinging grain lies on the rock face: a drop becomes a water film stretched down the slope (a run that
// grows with age, wider at the moment of impact), foam a flat patch. Stretch factors are by eye.

cbuffer CameraCB : register(b0)
{
    row_major float4x4 viewProj;
    row_major float4x4 world;
    float4 extra0;   // xyz camera position
    float4 extra1;
    float4 extra2;
};

struct VSInput
{
    float3 position : POSITION;
    float3 normal   : NORMAL;
    float3 color    : COLOR;
    float2 uv       : TEXCOORD0;
    float rockNormal : TEXCOORD1;
};

struct PSInput
{
    float4 svPosition : SV_POSITION;
    float2 corner     : TEXCOORD0;   // -1..1 across the sprite
    float3 grain      : TEXCOORD1;   // kind, opacity, density
    float3 right      : TEXCOORD2;   // world-space sprite axes, for the sphere normal
    float3 up         : TEXCOORD3;
    float3 toCamera   : TEXCOORD4;
    float2 seedAge    : TEXCOORD5;
    float stuck       : TEXCOORD6;   // 1 = clinging to a rock (right x up = rock normal)
    float stretch     : TEXCOORD7;   // motion smear in radii on each side (corner.x spans +-(1 + stretch))
};

float3 DecodeRockNormal(float packed)
{
    const float qx = floor(packed / 2048.0f);
    const float qy = packed - qx * 2048.0f;
    float2 o = float2(qx, qy) / 2047.0f * 2.0f - 1.0f;
    float3 n = float3(o.x, 1.0f - abs(o.x) - abs(o.y), o.y);
    if (n.y < 0.0f) {
        const float2 folded = (1.0f - abs(n.zx)) * float2(n.x >= 0.0f ? 1.0f : -1.0f, n.z >= 0.0f ? 1.0f : -1.0f);
        n.x = folded.x;
        n.z = folded.y;
    }
    return normalize(n);
}

static const float2 kCorners[4] = { float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(-1.0f, 1.0f), float2(1.0f, 1.0f) };

PSInput VSMain(VSInput input, uint vertexId : SV_VertexID)
{
    const float2 corner = kCorners[vertexId & 3u];
    PSInput output;
    const float3 toCamera = normalize(extra0.xyz - input.position);
    float3 right;
    float3 up;
    const bool fizz = input.uv.x >= 0.0f;
    const bool stuck = input.uv.y >= 2.0f;
    const float age = stuck ? input.uv.y - 2.0f : input.uv.y;
    float3 centre = input.position;
    float2 extent = float2(1.0f, 1.0f);
    if (stuck && input.rockNormal >= 0.0f) {
        // On the rock face: up = up the slope, right = along the contour, so right x up = n.
        const float3 n = DecodeRockNormal(input.rockNormal);
        float3 upSlope = float3(0.0f, 1.0f, 0.0f) - n * n.y;
        if (dot(upSlope, upSlope) < 1e-6f) {
            upSlope = abs(n.x) < 0.9f ? cross(n, float3(1.0f, 0.0f, 0.0f)) : cross(n, float3(0.0f, 0.0f, 1.0f));
        }
        up = normalize(upSlope);
        right = normalize(cross(up, n));
        if (int(input.color.x + 0.5f) == 0) {
            // Water: spreads to 1.8x on impact, then runs down to 2.6x long and 1.1x wide. The top stays put.
            const float spread = saturate(age * 4.0f);
            extent = float2(lerp(1.8f, 1.1f, spread), lerp(1.3f, 2.6f, age));
            centre -= up * (extent.y - 1.0f) * input.normal.z;
        }
        centre += n * 0.01f;   // off the rock, against z-fighting
    } else if (stuck) {
        const float3 worldUp = abs(toCamera.y) > 0.99f ? float3(0.0f, 0.0f, 1.0f) : float3(0.0f, 1.0f, 0.0f);
        right = normalize(cross(worldUp, toCamera));
        up = cross(toCamera, right);
    } else if (int(input.color.x + 0.5f) == 1 && fizz) {
        // Fizzing foam: a young grain is a small heap of bubbles standing on the water, so it faces the
        // camera around the vertical; it lies down into a horizontal film as it ages.
        const float3 flatCam = normalize(float3(toCamera.x, 0.0f, toCamera.z) + float3(1e-4f, 0.0f, 0.0f));
        const float3 standRight = normalize(cross(float3(0.0f, 1.0f, 0.0f), flatCam));
        const float stand = saturate(1.0f - age * 1.6f);
        right = standRight;
        up = normalize(lerp(cross(standRight, float3(0.0f, 1.0f, 0.0f)), float3(0.0f, 1.0f, 0.0f) * 0.6f + flatCam * 0.4f, stand));
    } else if (int(input.color.x + 0.5f) == 1) {
        // Foam lies on the water: a horizontal quad, seen edge-on as a thin streak from a low camera.
        right = float3(1.0f, 0.0f, 0.0f);
        up = float3(0.0f, 0.0f, 1.0f);
    } else {
        // Spray and bubbles: spherical billboard (a camera looking straight down still gets a right axis).
        const float3 worldUp = abs(toCamera.y) > 0.99f ? float3(0.0f, 0.0f, 1.0f) : float3(0.0f, 1.0f, 0.0f);
        right = normalize(cross(worldUp, toCamera));
        up = cross(toCamera, right);
    }
    const float radius = input.normal.z;
    float stretch = 0.0f;
    if (!stuck) {
        // Shutter smear: half the travel on each side of the centre, along the sprite plane.
        const float3 motion = float3(input.normal.xy, input.rockNormal);
        const float3 planar = motion - toCamera * dot(motion, toCamera);
        const float planarLength = length(planar);
        if (planarLength > 0.05f * radius) {
            right = planar / planarLength;
            up = normalize(cross(toCamera, right));
            stretch = 0.5f * planarLength / max(radius, 1e-4f);
            extent.x = 1.0f + stretch;
        }
    }
    const float3 worldPos = centre + (right * corner.x * extent.x + up * corner.y * extent.y) * radius;
    output.svPosition = mul(float4(worldPos, 1.0f), viewProj);
    output.corner = corner * float2(1.0f + stretch, 1.0f);
    output.stretch = stretch;
    output.grain = input.color;
    output.right = right;
    output.up = up;
    output.toCamera = toCamera;
    output.seedAge = float2(input.uv.x, age);
    output.stuck = (stuck && input.rockNormal >= 0.0f) ? 1.0f : 0.0f;
    return output;
}
