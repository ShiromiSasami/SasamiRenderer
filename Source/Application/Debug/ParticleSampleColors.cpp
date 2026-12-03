#include "Application/Debug/ParticleSampleColors.h"

#include "Application/Loader/AssetLoader.h"
#include "Common/Tools/ScopedPerfTimer.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <string>

namespace SasamiEngine::Application::Debug
{
    namespace
    {
        struct CpuImage
        {
            std::vector<uint8_t> pixels; // RGBA8
            UINT width = 0;
            UINT height = 0;
        };

        float SrgbToLinear(float c)
        {
            return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
        }

        float LinearToSrgb(float c)
        {
            c = (std::min)((std::max)(c, 0.0f), 1.0f);
            return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
        }

        uint32_t Pack(float r, float g, float b, float a)
        {
            auto byte = [](float v) {
                return static_cast<uint32_t>(std::lround((std::min)((std::max)(v, 0.0f), 1.0f) * 255.0f));
            };
            return byte(r) | (byte(g) << 8) | (byte(b) << 16) | (byte(a) << 24);
        }

        int WrapTexel(float coord, UINT size)
        {
            const float f = coord - std::floor(coord);
            return (std::min)(static_cast<int>(f * static_cast<float>(size)), static_cast<int>(size) - 1);
        }
    }

    void BuildParticleSampleColors(const SkinnedModelData& model, const Renderer::ParticleCharacter::SurfaceSampleSet& set,
                                   std::vector<uint32_t>& outColors, ParticleSampleColorStats& outStats)
    {
        const auto start = std::chrono::steady_clock::now();
        outStats = ParticleSampleColorStats{};

        // One image per mesh (nullptr = baseColor only), shared between meshes with the same path.
        std::map<std::string, CpuImage> cache;
        std::vector<const CpuImage*> meshImage(model.meshes.size(), nullptr);
        for (size_t m = 0; m < model.meshes.size(); ++m) {
            const std::string path = m < model.albedoTexturePaths.size() ? model.albedoTexturePaths[m] : std::string();
            if (path.empty()) {
                ++outStats.untexturedMeshes;
                continue;
            }
            auto it = cache.find(path);
            if (it == cache.end()) {
                CpuImage image;
                const std::wstring wide(path.begin(), path.end());
                if (!AssetLoader::LoadRgba8ViaWIC(wide, image.pixels, image.width, image.height)
                    || image.width == 0 || image.height == 0) {
                    image = CpuImage{};
                }
                it = cache.emplace(path, std::move(image)).first;
            }
            if (it->second.width == 0) {
                ++outStats.untexturedMeshes;
                continue;
            }
            meshImage[m] = &it->second;
            ++outStats.texturedMeshes;
        }

        outColors.resize(set.samples.size());
        for (size_t i = 0; i < set.samples.size(); ++i) {
            const Renderer::ParticleCharacter::SurfaceSample& s = set.samples[i];
            const float* factor = s.mesh < model.materials.size() ? model.materials[s.mesh].baseColor : nullptr;
            float linear[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
            if (factor != nullptr) {
                for (int c = 0; c < 4; ++c) linear[c] = factor[c];
            }
            const CpuImage* image = s.mesh < meshImage.size() ? meshImage[s.mesh] : nullptr;
            if (image != nullptr) {
                const int x = WrapTexel(s.uv[0], image->width);
                const int y = WrapTexel(s.uv[1], image->height);
                const uint8_t* texel = &image->pixels[(static_cast<size_t>(y) * image->width + x) * 4];
                for (int c = 0; c < 3; ++c) linear[c] *= SrgbToLinear(texel[c] / 255.0f);
                linear[3] *= texel[3] / 255.0f;
            }
            outColors[i] = Pack(LinearToSrgb(linear[0]), LinearToSrgb(linear[1]), LinearToSrgb(linear[2]), 1.0f);
        }
        outStats.loadMs = Common::Performance::MillisecondsSince(start);
    }
}
