// GlobalIlluminationSurfaceCache.cpp
// Surface cache S2: the owner of the mesh-card build and the sun light baked into its texels with SWRT
// shadow rays (moved from RendererSurfaceCache.cpp). Runs only when the `surfacecache` command asks; the
// frame tail only keeps the SWRT BVH updated while a light request waits for it.
#include "Renderer/GI/GlobalIlluminationSystem.h"

#include "Common/Math/MathUtil.h"
#include "Renderer/Scene/LightSystem.h"
#include "Renderer/SurfaceCache/GpuSurfaceCacheSunLighter.h"
#include "Renderer/SurfaceCache/SurfaceCacheScene.h"

#include <algorithm>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

namespace SasamiEngine::Renderer
{
    void GlobalIlluminationSystem::SetSurfaceCacheScene(std::shared_ptr<SurfaceCache::SurfaceCacheScene> scene)
    {
        m_surfaceCacheScene = std::move(scene);
    }

    void GlobalIlluminationSystem::StepSurfaceCacheBvh(bool swrtReady, IRHIDevice* device, CommandList* cmdList)
    {
        if (!m_surfaceCacheBvhRequested || !cmdList)
            return;
        // Same gate as the GI bake (GlobalIlluminationSystem.cpp). UpdateScene starts the async BVH build
        // and uploads it on a later call; LightSurfaceCacheSun clears the request once it is valid.
        if (swrtReady)
            m_rayTracing.SoftwareTracer().UpdateScene(m_rayTracing.Scene(), *device, *cmdList);
    }

    bool GlobalIlluminationSystem::LightSurfaceCacheSun(const SurfaceCache::SurfaceCacheSunSettings& settings, const LightSystem& lights,
                                                        IRHIDevice* device, bool& outPending, std::string& outError)
    {
        namespace SC = SurfaceCache;
        outPending = false;
        const std::shared_ptr<SC::SurfaceCacheScene> scene = m_surfaceCacheScene;
        if (!scene || !scene->ok) {
            outError = "no finished surface cache build";
            return false;
        }
        if (!device) {
            outError = "no device";
            return false;
        }

        const GpuSoftwareRayTracer::BvhGpuAddresses bvhAddrs = m_rayTracing.SoftwareTracer().GetBvhGpuAddresses();
        if (!bvhAddrs.valid) {
            m_surfaceCacheBvhRequested = true;
            outPending = true;
            outError = "SWRT BVH not ready (missingMask=" + std::to_string(bvhAddrs.missingMask) + "); requested, retry";
            return false;
        }
        m_surfaceCacheBvhRequested = false;

        if (!m_surfaceCacheSunLighter)
            m_surfaceCacheSunLighter = std::make_unique<SC::GpuSurfaceCacheSunLighter>();
        if (!m_surfaceCacheSunLighter->Initialize(*device, outError))
            return false;

        const auto t0 = std::chrono::steady_clock::now();

        // Toward the light, as the GI bake passes it (GlobalIlluminationSystem.cpp).
        const auto dirLight = lights.GetDirectionalLightSettings();
        float forward[3];
        Math::DirectionFromYawPitch(dirLight.yaw, dirLight.pitch, forward);
        float toSun[3] = { -forward[0], -forward[1], -forward[2] };
        const float toSunLength = std::sqrt(toSun[0] * toSun[0] + toSun[1] * toSun[1] + toSun[2] * toSun[2]);
        if (toSunLength <= 0.0f) {
            outError = "directional light direction is zero";
            return false;
        }
        for (float& c : toSun)
            c /= toSunLength;

        SC::SurfaceCacheSunLight sun;
        sun.settings = settings;
        std::copy(toSun, toSun + 3, sun.toSun);
        const SC::MeshCardBuild& build = scene->build;
        sun.cardOffset.resize(build.cards.size());
        uint64_t totalTexels = 0;
        for (size_t c = 0; c < build.cards.size(); ++c) {
            sun.cardOffset[c] = totalTexels;
            totalTexels += static_cast<uint64_t>(build.cards[c].width) * build.cards[c].height;
        }
        sun.values.assign(static_cast<size_t>(totalTexels), SC::SurfaceCacheSunLight::EMPTY);

        // Gather the texels that face the sun; the rest are 0 without a ray.
        std::vector<SC::SurfaceCacheTexelSampleGpu> samples;
        std::vector<uint64_t> sampleTexel; // index into sun.values
        std::vector<float> sampleNdotL;
        float boundsMin[3] = { FLT_MAX, FLT_MAX, FLT_MAX };
        float boundsMax[3] = { -FLT_MAX, -FLT_MAX, -FLT_MAX };
        for (size_t c = 0; c < build.cards.size(); ++c) {
            const SC::MeshCard& card = build.cards[c];
            const SC::MeshCardInput& input = scene->inputs[card.input];
            for (uint32_t y = 0; y < card.height; ++y) {
                for (uint32_t x = 0; x < card.width; ++x) {
                    const uint64_t valueIndex = sun.cardOffset[c] + card.TexelIndex(x, y);
                    float position[3];
                    float normal[3];
                    if (!SC::CardTexelWorldSample(input, card, x, y, position, normal)) {
                        ++sun.emptyTexels;
                        continue;
                    }
                    for (int k = 0; k < 3; ++k) {
                        boundsMin[k] = std::min(boundsMin[k], position[k]);
                        boundsMax[k] = std::max(boundsMax[k], position[k]);
                    }
                    const float ndotl = normal[0] * toSun[0] + normal[1] * toSun[1] + normal[2] * toSun[2];
                    if (ndotl <= 0.0f) {
                        sun.values[static_cast<size_t>(valueIndex)] = 0.0f;
                        ++sun.facingAwayTexels;
                        continue;
                    }
                    SC::SurfaceCacheTexelSampleGpu sample{};
                    std::copy(position, position + 3, sample.position);
                    std::copy(normal, normal + 3, sample.normal);
                    samples.push_back(sample);
                    sampleTexel.push_back(valueIndex);
                    sampleNdotL.push_back(ndotl);
                }
            }
        }
        const auto t1 = std::chrono::steady_clock::now();
        sun.gatherMs = std::chrono::duration<double, std::milli>(t1 - t0).count();

        float maxDistance = settings.maxDistance;
        if (maxDistance <= 0.0f) {
            float diagonal = 0.0f;
            if (boundsMin[0] <= boundsMax[0]) {
                const float d[3] = { boundsMax[0] - boundsMin[0], boundsMax[1] - boundsMin[1], boundsMax[2] - boundsMin[2] };
                diagonal = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            }
            maxDistance = std::max(1.0f, 2.0f * diagonal);
        }

        SC::SurfaceCacheBvhAddresses bvh;
        bvh.bvhNodes = bvhAddrs.bvhNodes;
        bvh.triangles = bvhAddrs.triangles;
        bvh.meshInfo = bvhAddrs.meshInfo;
        bvh.instances = bvhAddrs.instances;
        bvh.tlasNodes = bvhAddrs.tlasNodes;
        bvh.materials = bvhAddrs.materials;
        std::vector<uint32_t> visible;
        if (!m_surfaceCacheSunLighter->Trace(bvh, samples, toSun, settings.normalBias, maxDistance,
                                             settings.samplesPerSubmit, visible, sun.submits, outError))
            return false;
        for (size_t i = 0; i < samples.size(); ++i) {
            const bool lit = visible[i] != 0u;
            sun.values[static_cast<size_t>(sampleTexel[i])] = lit ? sampleNdotL[i] : 0.0f;
            (lit ? sun.litTexels : sun.shadowedTexels) += 1;
        }
        sun.traceMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
        sun.settings.maxDistance = maxDistance;
        sun.valid = true;
        scene->sun = std::move(sun);
        return true;
    }
}
