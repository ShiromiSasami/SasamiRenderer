#include "Renderer/Clouds/VoxelCloudMarcher.h"

import Sasami.Common;

#include <algorithm>
#include <cmath>

namespace SasamiEngine::inline Renderer::Clouds
{
    namespace
    {
        constexpr float PI = 3.14159265358979f;

        float Saturate(float v)
        {
            return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
        }

        void Normalize3(float v[3])
        {
            const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
            if (length > 0.0f) {
                v[0] /= length;
                v[1] /= length;
                v[2] /= length;
            }
        }

        // Slab test against [0, dims] in voxel space.
        bool IntersectBox(const float dims[3], const float origin[3], const float direction[3],
                          float& outNear, float& outFar)
        {
            float tNear = 0.0f;
            float tFar = 3.0e38f;
            for (int axis = 0; axis < 3; ++axis) {
                if (std::fabs(direction[axis]) < 1.0e-12f) {
                    if (origin[axis] < 0.0f || origin[axis] > dims[axis]) {
                        return false;
                    }
                    continue;
                }
                const float inv = 1.0f / direction[axis];
                float t0 = (0.0f - origin[axis]) * inv;
                float t1 = (dims[axis] - origin[axis]) * inv;
                if (t0 > t1) {
                    std::swap(t0, t1);
                }
                tNear = std::max(tNear, t0);
                tFar = std::min(tFar, t1);
                if (tNear > tFar) {
                    return false;
                }
            }
            outNear = tNear;
            outFar = tFar;
            return true;
        }

        float HenyeyGreenstein(float cosTheta, float g)
        {
            const float g2 = g * g;
            const float denom = std::max(1.0f + g2 - 2.0f * g * cosTheta, 1.0e-6f);
            return (1.0f - g2) / (4.0f * PI * denom * std::sqrt(denom));
        }

        // Jimenez 2014 interleaved gradient noise.
        float InterleavedGradientNoise(uint32_t x, uint32_t y)
        {
            const float f = 0.06711056f * static_cast<float>(x) + 0.00583715f * static_cast<float>(y);
            const float g = 52.9829189f * (f - std::floor(f));
            return g - std::floor(g);
        }

        uint8_t EncodeSrgb(float linear)
        {
            const float c = Saturate(linear);
            const float s = c <= 0.0031308f ? 12.92f * c : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
            return static_cast<uint8_t>(s * 255.0f + 0.5f);
        }

        // Normalized camera ray through the centre of pixel (column, row), top row first.
        void PixelRay(const Voxel::SdfTraceCamera& camera, uint32_t column, uint32_t row, uint32_t width,
                      uint32_t height, float outDir[3])
        {
            const float ndcY = 1.0f - 2.0f * (static_cast<float>(row) + 0.5f) / static_cast<float>(height);
            const float ndcX = 2.0f * (static_cast<float>(column) + 0.5f) / static_cast<float>(width) - 1.0f;
            const float sx = ndcX * camera.tanHalfFovX;
            const float sy = ndcY * camera.tanHalfFovY;
            for (int i = 0; i < 3; ++i) {
                outDir[i] = camera.forward[i] + camera.right[i] * sx + camera.up[i] * sy;
            }
            Normalize3(outDir);
        }

        struct RayResult
        {
            float radiance[3] = { 0.0f, 0.0f, 0.0f };
            float transmittance = 1.0f;
        };

        RayResult MarchRay(const VoxelCloudFields& fields, const VoxelCloudNoise& noise,
                           const VoxelCloudRenderSettings& settings, const float sunDir[3],
                           const float originVoxel[3], const float dir[3], float jitter, VoxelCloudImageStats& stats)
        {
            RayResult result;
            const float dims[3] = { static_cast<float>(fields.sdf.DimX()), static_cast<float>(fields.sdf.DimY()),
                                    static_cast<float>(fields.sdf.DimZ()) };
            float tNear = 0.0f;
            float tFar = 0.0f;
            if (!IntersectBox(dims, originVoxel, dir, tNear, tFar)) {
                return result;
            }
            ++stats.raysInBox;

            const VoxelCloudShapeSettings& shape = settings.shape;
            const float outset = ProfileOutset(shape);
            const float step = std::max(settings.step, 0.05f);
            const float cosTheta = dir[0] * sunDir[0] + dir[1] * sunDir[1] + dir[2] * sunDir[2];
            const float w = Saturate(settings.phaseForwardWeight);
            constexpr uint32_t MAX_OCTAVES = 8;
            const uint32_t octaves = std::min(std::max(settings.scatterOctaves, 1u), MAX_OCTAVES);
            float octavePhase[MAX_OCTAVES];
            float octaveWeight[MAX_OCTAVES];
            float octaveTau[MAX_OCTAVES];
            for (uint32_t i = 0; i < octaves; ++i) {
                const float scaleG = std::pow(settings.octaveEccentricity, static_cast<float>(i));
                octavePhase[i] = w * HenyeyGreenstein(cosTheta, settings.phaseForwardG * scaleG) +
                                 (1.0f - w) * HenyeyGreenstein(cosTheta, settings.phaseBackG * scaleG);
                octaveWeight[i] = std::pow(settings.octaveContribution, static_cast<float>(i));
                octaveTau[i] = std::pow(settings.octaveExtinction, static_cast<float>(i));
            }
            const float powderWeight = Saturate(settings.powder) * 0.5f * (1.0f - cosTheta);
            const float sun[3] = { settings.sunColor[0] * settings.sunIntensity,
                                   settings.sunColor[1] * settings.sunIntensity,
                                   settings.sunColor[2] * settings.sunIntensity };

            const uint32_t latticeCount = static_cast<uint32_t>(std::ceil((tFar - tNear) / step)) + 1u;
            uint32_t k = 0;
            while (k < latticeCount) {
                const float t = tNear + (jitter + static_cast<float>(k)) * step;
                if (t > tFar) {
                    break;
                }
                const float p[3] = { originVoxel[0] + dir[0] * t, originVoxel[1] + dir[1] * t,
                                     originVoxel[2] + dir[2] * t };
                float sdf = 0.0f;
                const float density = SampleVoxelCloudDensity(fields, noise, shape, p[0], p[1], p[2], &sdf);
                ++stats.latticePoints;
                if (density <= 0.0f) {
                    uint32_t jump = 1;
                    if (settings.skip && sdf >= outset) {
                        const float reach = (sdf - outset) * settings.skipScale;
                        const uint32_t safe = static_cast<uint32_t>(reach / step);
                        stats.skippedPoints += safe;
                        jump += safe;
                    }
                    k += jump;
                    continue;
                }
                ++stats.densitySamples;

                // Optical depth toward the sun.
                float tauLight = 0.0f;
                float lightT = 0.0f;
                float segment = std::max(settings.lightStep0, 0.05f);
                for (uint32_t i = 0; i < settings.lightSteps; ++i) {
                    const float mid = lightT + 0.5f * segment;
                    const float d = SampleVoxelCloudDensity(fields, noise, shape, p[0] + sunDir[0] * mid,
                                                            p[1] + sunDir[1] * mid, p[2] + sunDir[2] * mid);
                    tauLight += d * settings.extinction * segment;
                    lightT += segment;
                    segment *= 2.0f;
                    ++stats.lightSamples;
                }
                const float beer = std::exp(-tauLight);
                // Schneider 2015 "Beer-powder" 2 e^-d (1 - e^-2d), mixed in away from the sun only.
                const float beerPowder = 2.0f * beer * (1.0f - std::exp(-2.0f * tauLight));
                float sunScatter = octavePhase[0] * (beer + (beerPowder - beer) * powderWeight);
                for (uint32_t i = 1; i < octaves; ++i) {
                    sunScatter += octaveWeight[i] * octavePhase[i] * std::exp(-octaveTau[i] * tauLight);
                }

                const float height = Saturate(p[1] / std::max(dims[1], 1.0f));
                const float sigmaT = density * settings.extinction;
                const float sigmaS = sigmaT * Saturate(settings.albedo);
                const float stepTransmittance = std::exp(-sigmaT * step);
                for (int c = 0; c < 3; ++c) {
                    const float ambient = (settings.ambientBottom[c] +
                                           (settings.ambientTop[c] - settings.ambientBottom[c]) * height) *
                                          settings.ambientIntensity;
                    const float inScatter = sigmaS * (sun[c] * sunScatter + ambient / (4.0f * PI));
                    // Frostbite: integral of S e^-sigma_t x over the step. The max() keeps extinction=0 from
                    // giving 0/0 = NaN (the GPU twin does the same).
                    result.radiance[c] += result.transmittance * inScatter * (1.0f - stepTransmittance) /
                                          std::max(sigmaT, 1.0e-12f);
                }
                result.transmittance *= stepTransmittance;
                if (result.transmittance < 0.005f) {
                    break;
                }
                ++k;
            }
            return result;
        }
    }

    void RenderVoxelCloudImage(const VoxelCloudFields& fields, const VoxelCloudNoise& noise,
                               const VoxelCloudRenderSettings& settings, const Voxel::SdfTraceCamera& camera,
                               uint32_t width, uint32_t height, std::vector<uint8_t>& outBgra,
                               VoxelCloudImageStats& outStats, std::vector<float>* outTransmittance)
    {
        outBgra.assign(static_cast<size_t>(width) * height * 4, 0);
        if (outTransmittance) {
            outTransmittance->assign(static_cast<size_t>(width) * height, 1.0f);
        }
        outStats = VoxelCloudImageStats{};
        if (width == 0 || height == 0) {
            return;
        }
        float sunDir[3] = { settings.sunDirection[0], settings.sunDirection[1], settings.sunDirection[2] };
        Normalize3(sunDir);
        const float voxelSize = fields.desc.voxelSize > 0.0f ? fields.desc.voxelSize : 1.0f;
        const float inv = 1.0f / voxelSize;
        const float originVoxel[3] = { (camera.position[0] - fields.desc.origin[0]) * inv,
                                       (camera.position[1] - fields.desc.origin[1]) * inv,
                                       (camera.position[2] - fields.desc.origin[2]) * inv };

        std::vector<float> radianceTransmittance(static_cast<size_t>(width) * height * 4);
        std::vector<VoxelCloudImageStats> rowStats(height);
        Common::JobSystem::ParallelFor(height, [&](uint32_t row) {
            VoxelCloudImageStats& stats = rowStats[row];
            for (uint32_t column = 0; column < width; ++column) {
                float dir[3];
                PixelRay(camera, column, row, width, height, dir);
                RayResult ray;
                if (!fields.Empty()) {
                    ray = MarchRay(fields, noise, settings, sunDir, originVoxel, dir,
                                   InterleavedGradientNoise(column, row), stats);
                }
                if (ray.transmittance < 0.99f) {
                    ++stats.coveredPixels;
                }
                const size_t index = static_cast<size_t>(row) * width + column;
                if (outTransmittance) {
                    (*outTransmittance)[index] = ray.transmittance;
                }
                float* out = radianceTransmittance.data() + index * 4;
                out[0] = ray.radiance[0];
                out[1] = ray.radiance[1];
                out[2] = ray.radiance[2];
                out[3] = ray.transmittance;
            }
        });
        ComposeVoxelCloudImage(settings, camera, width, height, radianceTransmittance, outBgra);
        for (const VoxelCloudImageStats& stats : rowStats) {
            outStats.raysInBox += stats.raysInBox;
            outStats.latticePoints += stats.latticePoints;
            outStats.skippedPoints += stats.skippedPoints;
            outStats.densitySamples += stats.densitySamples;
            outStats.lightSamples += stats.lightSamples;
            outStats.coveredPixels += stats.coveredPixels;
        }
    }

    void ComposeVoxelCloudImage(const VoxelCloudRenderSettings& settings, const Voxel::SdfTraceCamera& camera,
                                uint32_t width, uint32_t height, const std::vector<float>& radianceTransmittance,
                                std::vector<uint8_t>& outBgra)
    {
        outBgra.assign(static_cast<size_t>(width) * height * 4, 0);
        if (width == 0 || height == 0 || radianceTransmittance.size() < static_cast<size_t>(width) * height * 4) {
            return;
        }
        float sunDir[3] = { settings.sunDirection[0], settings.sunDirection[1], settings.sunDirection[2] };
        Normalize3(sunDir);
        Common::JobSystem::ParallelFor(height, [&](uint32_t row) {
            for (uint32_t column = 0; column < width; ++column) {
                float dir[3];
                PixelRay(camera, column, row, width, height, dir);
                const size_t index = static_cast<size_t>(row) * width + column;
                const float* ray = radianceTransmittance.data() + index * 4;

                // Background: zenith / horizon gradient plus a soft sun glow (look values).
                const float up = Saturate(dir[1] * 0.5f + 0.5f);
                const float horizon[3] = { 0.78f, 0.84f, 0.92f };
                const float zenith[3] = { 0.26f, 0.45f, 0.80f };
                const float sunDot = std::max(0.0f, dir[0] * sunDir[0] + dir[1] * sunDir[1] + dir[2] * sunDir[2]);
                const float glow = std::pow(sunDot, 64.0f) * 2.0f;
                float colour[3];
                for (int c = 0; c < 3; ++c) {
                    const float sky = horizon[c] + (zenith[c] - horizon[c]) * up + glow * settings.sunColor[c];
                    const float linear = sky * ray[3] + ray[c];
                    colour[c] = 1.0f - std::exp(-linear * settings.exposure);
                }
                uint8_t* pixel = outBgra.data() + index * 4;
                pixel[0] = EncodeSrgb(colour[2]);
                pixel[1] = EncodeSrgb(colour[1]);
                pixel[2] = EncodeSrgb(colour[0]);
                pixel[3] = 255;
            }
        });
    }

    Voxel::SdfTraceCamera FrameVoxelCloudCamera(const Voxel::VoxelGridDesc& desc, float aspectRatio)
    {
        Voxel::SdfTraceCamera camera;
        const float size[3] = { static_cast<float>(desc.dimX) * desc.voxelSize,
                                static_cast<float>(desc.dimY) * desc.voxelSize,
                                static_cast<float>(desc.dimZ) * desc.voxelSize };
        const float centre[3] = { desc.origin[0] + 0.5f * size[0], desc.origin[1] + 0.5f * size[1],
                                  desc.origin[2] + 0.5f * size[2] };
        const float radius = 0.5f * std::sqrt(size[0] * size[0] + size[1] * size[1] + size[2] * size[2]);
        camera.tanHalfFovY = std::tan(30.0f * PI / 180.0f);
        camera.tanHalfFovX = camera.tanHalfFovY * (aspectRatio > 0.0f ? aspectRatio : 1.0f);
        // The bounding sphere is loose around flat boxes; 0.8 of the sphere fit still keeps them in view.
        const float distance = radius / camera.tanHalfFovY * 0.8f;
        float forward[3] = { 0.0f, -0.22f, 1.0f };
        Normalize3(forward);
        for (int i = 0; i < 3; ++i) {
            camera.position[i] = centre[i] - forward[i] * distance;
            camera.forward[i] = forward[i];
        }
        // Left-handed (+x right, +y up, +z forward): right = up x forward.
        float right[3] = { forward[2], 0.0f, -forward[0] };
        Normalize3(right);
        camera.right[0] = right[0];
        camera.right[1] = right[1];
        camera.right[2] = right[2];
        camera.up[0] = forward[1] * right[2] - forward[2] * right[1];
        camera.up[1] = forward[2] * right[0] - forward[0] * right[2];
        camera.up[2] = forward[0] * right[1] - forward[1] * right[0];
        return camera;
    }
}
