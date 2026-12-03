// FireworkSprite_VS.hlsl
// Expands one firework star quad (FireworkSpriteRenderPass, FireworkSystem::BuildSpriteVertices) to face the
// camera. Vertex layout: position = star centre, normal = velocity (m/s), color = HDR emission,
// radius (TEXCOORD1) = sprite radius, uv.x = brightness 0..1. The quad corner comes from SV_VertexID
// (indices are 4 * star + corner).
// The quad is stretched along the velocity projected on the sprite plane into a streak of kStreakSeconds of
// travel (velocity-aligned billboard, as in the stretched-billboard mode of engine particle systems); the PS
// keeps a round head and thins the tail.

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
    float radius    : TEXCOORD1;
};

struct PSInput
{
    float4 svPosition : SV_POSITION;
    float2 corner     : TEXCOORD0;   // x across the streak in radii (-1 - stretch .. 1), y -1..1
    float3 emission   : TEXCOORD1;
    float stretch     : TEXCOORD2;   // streak length behind the head, in radii
};

static const float2 kCorners[4] = { float2(-1.0f, -1.0f), float2(1.0f, -1.0f), float2(-1.0f, 1.0f), float2(1.0f, 1.0f) };
static const float kStreakSeconds = 0.06f;   // by eye

PSInput VSMain(VSInput input, uint vertexId : SV_VertexID)
{
    const float2 corner = kCorners[vertexId & 3u];
    const float3 toCamera = normalize(extra0.xyz - input.position);
    // Velocity projected on the sprite plane; the streak trails behind the head (along -velocity).
    const float3 motion = (input.normal - toCamera * dot(input.normal, toCamera)) * kStreakSeconds;
    const float motionLength = length(motion);
    float3 right;
    if (motionLength > input.radius * 0.05f) {
        right = motion / motionLength;
    } else {
        const float3 worldUp = abs(toCamera.y) < 0.99f ? float3(0.0f, 1.0f, 0.0f) : float3(1.0f, 0.0f, 0.0f);
        right = normalize(cross(worldUp, toCamera));
    }
    const float3 up = cross(toCamera, right);
    const float stretch = motionLength / max(input.radius, 1e-4f);
    // corner.x = -1 is pushed back by the streak, +1 stays at the head.
    const float x = corner.x < 0.0f ? -1.0f - stretch : 1.0f;
    const float3 worldPos = input.position + (right * x + up * corner.y) * input.radius;

    PSInput output;
    output.svPosition = mul(float4(worldPos, 1.0f), viewProj);
    output.corner = float2(x, corner.y);
    output.emission = input.color;
    output.stretch = stretch;
    return output;
}
