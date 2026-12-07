// GPU twin of the voxel cloud CPU reference (Source/Renderer/Clouds/VoxelCloudField.cpp SampleVoxelCloudDensity and
// VoxelCloudMarcher.cpp MarchRay): the same density, lattice, SDF space skip and lighting, step for step.
// Included by VoxelCloud_PS (frame draw) and VoxelCloudImage_CS (CPU comparison). All distances are in voxels.
// Differences from the CPU: the fields and noise are read with hardware trilinear filtering (8-bit weights) and
// the density / type / noise are stored as halves, so the images are close, not identical.

// Layout of VoxelCloudGpuConstants (VoxelCloudGpuVolume.h); the PS gets it through PushCameraCB (mvp, world, extra0..6).
cbuffer VoxelCloudCB : register(b0)
{
    row_major float4x4 u_ray;  // PS: inverse view-projection. CS: rows right*tanHalfFovX, up*tanHalfFovY, forward, (width, height)
    float4 u_camera;           // xyz = camera in voxels, w = lattice step
    float4 u_dims;             // xyz = grid dims, w = SDF outside the grid (NoFeatureDistance)
    float4 u_shape;            // outset, 1 / profile depth, 1 / noise tile, type override (< 0 = per-voxel type)
    float4 u_medium;           // density scale, extinction, albedo, skip scale (0 = no skip)
    float4 u_sunDir;           // xyz = toward the sun (normalized), w = powder
    float4 u_sun;              // rgb = sun colour * intensity, w = forward lobe weight
    float4 u_ambientTop;       // rgb = ambient at the grid top * intensity, w = forward g
    float4 u_ambientBottom;    // rgb = ambient at the grid bottom * intensity, w = back g
    float4 u_octaves;          // scattering octaves, a (extinction), b (contribution), c (eccentricity)
    float4 u_light;            // light steps, first light step, 0, 0
    float4 u_grid;             // xyz = grid origin (world), w = voxel size (world)
};

Texture3D<float> g_sdf     : register(t0);
Texture3D<float> g_density : register(t1);
Texture3D<float> g_type    : register(t2);
Texture3D<float> g_noiseR  : register(t3);
Texture3D<float> g_noiseG  : register(t4);
Texture3D<float> g_noiseB  : register(t5);
Texture3D<float> g_noiseA  : register(t6);
SamplerState g_clampSampler : register(s0);  // fields: clamp, as SampleVoxelScalarTrilinear clamps to the voxel centres
SamplerState g_wrapSampler  : register(s1);  // noise: wrap, as SampleVoxelCloudNoise

static const float VOXEL_CLOUD_PI = 3.14159265358979f;
static const uint VOXEL_CLOUD_MAX_OCTAVES = 8;

float VoxelCloudHG(float cosTheta, float g)
{
    const float g2 = g * g;
    const float denom = max(1.0f + g2 - 2.0f * g * cosTheta, 1.0e-6f);
    return (1.0f - g2) / (4.0f * VOXEL_CLOUD_PI * denom * sqrt(denom));
}

// Jimenez 2014 interleaved gradient noise (integer pixel coordinates, as the CPU marcher).
float VoxelCloudIgn(float2 pixel)
{
    return frac(52.9829189f * frac(0.06711056f * pixel.x + 0.00583715f * pixel.y));
}

// UprezDensity: Nubis^3 up-rez of the dimensional profile by the RGBA noise.
float VoxelCloudUprez(float profile, float type, float4 n)
{
    const float wispy = lerp(n.r, n.g, profile);
    const float billowy = lerp(0.3f * n.b, 0.3f * n.a, pow(profile, 0.25f));
    const float composite = lerp(wispy, billowy, saturate(type));
    return saturate((profile - composite) / max(1.0f - composite, 1.0e-4f));
}

// SampleVoxelCloudDensity at voxel-space point v (voxel (x,y,z) has its centre at x+0.5 ...).
float SampleVoxelCloud(float3 v, out float sdf)
{
    if (any(v < 0.0f) || any(v > u_dims.xyz)) {
        sdf = u_dims.w;
        return 0.0f;
    }
    const float3 uvw = v / u_dims.xyz;
    sdf = g_sdf.SampleLevel(g_clampSampler, uvw, 0.0f);
    const float profile = saturate((u_shape.x - sdf) * u_shape.y);
    if (profile <= 0.0f) {
        return 0.0f;
    }
    const float voxelDensity = g_density.SampleLevel(g_clampSampler, uvw, 0.0f);
    const float type = u_shape.w >= 0.0f ? u_shape.w : g_type.SampleLevel(g_clampSampler, uvw, 0.0f);
    const float3 n = v * u_shape.z;
    const float4 noise = float4(g_noiseR.SampleLevel(g_wrapSampler, n, 0.0f), g_noiseG.SampleLevel(g_wrapSampler, n, 0.0f),
                                g_noiseB.SampleLevel(g_wrapSampler, n, 0.0f), g_noiseA.SampleLevel(g_wrapSampler, n, 0.0f));
    return VoxelCloudUprez(profile, type, noise) * voxelDensity * u_medium.x;
}

// Slab test against [0, dims].
bool IntersectVoxelCloudGrid(float3 o, float3 d, out float tNear, out float tFar)
{
    tNear = 0.0f;
    tFar = 3.0e38f;
    [unroll]
    for (int axis = 0; axis < 3; ++axis) {
        if (abs(d[axis]) < 1.0e-12f) {
            if (o[axis] < 0.0f || o[axis] > u_dims[axis]) {
                return false;
            }
            continue;
        }
        const float inv = 1.0f / d[axis];
        const float t0 = (0.0f - o[axis]) * inv;
        const float t1 = (u_dims[axis] - o[axis]) * inv;
        tNear = max(tNear, min(t0, t1));
        tFar = min(tFar, max(t0, t1));
        if (tNear > tFar) {
            return false;
        }
    }
    return true;
}

// MarchRay. origin and the normalized dir in voxel space; samples beyond tLimit (scene depth) are not taken.
// Returns (radiance, transmittance).
float4 MarchVoxelCloud(float3 origin, float3 dir, float jitter, float tLimit)
{
    float tNear, tFar;
    if (!IntersectVoxelCloudGrid(origin, dir, tNear, tFar)) {
        return float4(0.0f, 0.0f, 0.0f, 1.0f);
    }
    const float step = u_camera.w;
    const float outset = u_shape.x;
    const float extinction = u_medium.y;
    const float cosTheta = dot(dir, u_sunDir.xyz);
    const float w = saturate(u_sun.w);
    const uint octaves = clamp((uint)u_octaves.x, 1u, VOXEL_CLOUD_MAX_OCTAVES);
    float octavePhase[VOXEL_CLOUD_MAX_OCTAVES];
    float octaveWeight[VOXEL_CLOUD_MAX_OCTAVES];
    float octaveTau[VOXEL_CLOUD_MAX_OCTAVES];
    for (uint i = 0; i < octaves; ++i) {
        const float scaleG = pow(u_octaves.w, (float)i);
        octavePhase[i] = w * VoxelCloudHG(cosTheta, u_ambientTop.w * scaleG) +
                         (1.0f - w) * VoxelCloudHG(cosTheta, u_ambientBottom.w * scaleG);
        octaveWeight[i] = pow(u_octaves.z, (float)i);
        octaveTau[i] = pow(u_octaves.y, (float)i);
    }
    const float powderWeight = saturate(u_sunDir.w) * 0.5f * (1.0f - cosTheta);
    const uint lightSteps = (uint)u_light.x;

    const float latticeSpan = ceil((tFar - tNear) / step) + 1.0f;
    const uint latticeCount = (uint)latticeSpan;
    tFar = min(tFar, tLimit);
    float3 radiance = float3(0.0f, 0.0f, 0.0f);
    float transmittance = 1.0f;
    uint k = 0;
    [loop]
    while (k < latticeCount) {
        const float t = tNear + (jitter + (float)k) * step;
        if (t > tFar) {
            break;
        }
        const float3 p = origin + dir * t;
        float sdf;
        const float density = SampleVoxelCloud(p, sdf);
        if (density <= 0.0f) {
            uint jump = 1u;
            if (sdf >= outset) {
                // min() only keeps the cast in range; it never shortens a jump that stays inside the lattice.
                jump += (uint)min((sdf - outset) * u_medium.w / step, latticeSpan);
            }
            k += jump;
            continue;
        }

        // Optical depth toward the sun.
        float tauLight = 0.0f;
        float lightT = 0.0f;
        float segment = u_light.y;
        [loop]
        for (uint s = 0; s < lightSteps; ++s) {
            const float mid = lightT + 0.5f * segment;
            float unusedSdf;
            tauLight += SampleVoxelCloud(p + u_sunDir.xyz * mid, unusedSdf) * extinction * segment;
            lightT += segment;
            segment *= 2.0f;
        }
        const float beer = exp(-tauLight);
        // Schneider 2015 "Beer-powder" 2 e^-d (1 - e^-2d), mixed in away from the sun only.
        const float beerPowder = 2.0f * beer * (1.0f - exp(-2.0f * tauLight));
        float sunScatter = octavePhase[0] * (beer + (beerPowder - beer) * powderWeight);
        for (uint o = 1; o < octaves; ++o) {
            sunScatter += octaveWeight[o] * octavePhase[o] * exp(-octaveTau[o] * tauLight);
        }

        const float height = saturate(p.y / max(u_dims.y, 1.0f));
        const float sigmaT = density * extinction;
        const float sigmaS = sigmaT * saturate(u_medium.z);
        const float stepTransmittance = exp(-sigmaT * step);
        const float3 ambient = u_ambientBottom.rgb + (u_ambientTop.rgb - u_ambientBottom.rgb) * height;
        const float3 inScatter = sigmaS * (u_sun.rgb * sunScatter + ambient / (4.0f * VOXEL_CLOUD_PI));
        // Frostbite: integral of S e^-sigma_t x over the step. The max() keeps extinction=0 from writing NaN
        // into SceneColor (the CPU march does the same).
        radiance += transmittance * inScatter * (1.0f - stepTransmittance) / max(sigmaT, 1.0e-12f);
        transmittance *= stepTransmittance;
        if (transmittance < 0.005f) {
            break;
        }
        ++k;
    }
    return float4(radiance, transmittance);
}
