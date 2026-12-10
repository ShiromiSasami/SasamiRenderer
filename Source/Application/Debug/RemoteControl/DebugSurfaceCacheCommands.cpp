#include "Application/Debug/RemoteControl/DebugSurfaceCacheCommands.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/RemoteControl/DebugCommandRegistry.h"
#include "Application/Object/StaticModel.h"
#include "Renderer/Capture/PngWriter.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/SurfaceCache/MeshCards.h"
#include "Renderer/SurfaceCache/SurfaceCacheScene.h"
#include "Renderer/SurfaceCache/SurfaceCacheSelfTest.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        namespace SC = Renderer::SurfaceCache;
        using SurfaceCacheSceneBuild = SC::SurfaceCacheScene;

        struct SurfaceCacheCommandState
        {
            std::mutex mutex;
            std::thread worker;
            std::atomic<bool> running{ false };
            std::chrono::steady_clock::time_point started;
            // Finished build (ok or failed) not yet handed to the renderer (Publish, main thread).
            std::shared_ptr<SurfaceCacheSceneBuild> latest;

            ~SurfaceCacheCommandState()
            {
                if (worker.joinable())
                    worker.join();
            }
        };

        SurfaceCacheCommandState& State()
        {
            static SurfaceCacheCommandState state;
            return state;
        }

        void Multiply(const float a[16], const float b[16], float out[16])
        {
            for (int r = 0; r < 4; ++r) {
                for (int c = 0; c < 4; ++c) {
                    float sum = 0.0f;
                    for (int k = 0; k < 4; ++k)
                        sum += a[r * 4 + k] * b[k * 4 + c];
                    out[r * 4 + c] = sum;
                }
            }
        }

        void RunBuild(std::shared_ptr<SurfaceCacheSceneBuild> scene)
        {
            const auto t0 = std::chrono::steady_clock::now();
            scene->ok = SC::BuildMeshCards(scene->inputs, scene->settings, scene->build, &scene->error);
            if (scene->ok)
                scene->overlap = SC::CountAtlasOverlapTexels(scene->build, scene->settings.padding);
            scene->buildMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();

            SurfaceCacheCommandState& state = State();
            std::lock_guard<std::mutex> lock(state.mutex);
            state.latest = std::move(scene);
            state.running = false;
        }

        std::string DescribeSun(const SC::SurfaceCacheSunLight& sun)
        {
            std::ostringstream out;
            out << std::fixed << std::setprecision(3)
                << "sun toSun=" << sun.toSun[0] << "," << sun.toSun[1] << "," << sun.toSun[2]
                << " lit=" << sun.litTexels << " shadowed=" << sun.shadowedTexels
                << " facingAway=" << sun.facingAwayTexels << " empty=" << sun.emptyTexels
                << " bias=" << sun.settings.normalBias << " dist=" << sun.settings.maxDistance
                << " submits=" << sun.submits << std::setprecision(1)
                << " gatherMs=" << sun.gatherMs << " traceMs=" << sun.traceMs;
            return out.str();
        }

        std::string Describe(const SurfaceCacheSceneBuild& scene)
        {
            std::ostringstream out;
            out << std::fixed << std::setprecision(4);
            if (!scene.ok) {
                out << "ERR " << scene.error << " inputs=" << scene.inputs.size() << " buildMs=" << scene.buildMs;
                return out.str();
            }
            const SC::MeshCardBuild& build = scene.build;
            // Inputs whose sampled coverage is below 90%: how much of the scene the 6 box cards miss.
            size_t poorInputs = 0;
            for (double coverage : build.inputCoverage)
                poorInputs += coverage < 0.9 ? 1 : 0;
            const double pageTexels = static_cast<double>(build.pageWidth) * build.pageHeight;
            out << "OK inputs=" << scene.inputs.size() << " tris=" << scene.triangles
                << " cards=" << build.cards.size() << " droppedFlat=" << build.droppedFlatCards
                << " droppedEmpty=" << build.droppedEmptyCards
                << " page=" << build.pageWidth << "x" << build.pageHeight
                << " util=" << (pageTexels > 0.0 ? build.cardTexels / pageTexels : 0.0)
                << " captured=" << (build.cardTexels ? static_cast<double>(build.coveredTexels) / build.cardTexels : 0.0)
                << " coverage=" << build.Coverage() << " inputsBelow90=" << poorInputs
                << " degenerate=" << build.degenerateTriangles
                << " overlap=";
            if (scene.overlap == UINT64_MAX)
                out << "unchecked";
            else if (scene.overlap == UINT64_MAX - 1)
                out << "outside";
            else
                out << scene.overlap;
            out << " captureMB=" << std::setprecision(1) << build.CaptureBytes() / (1024.0 * 1024.0)
                << " buildMs=" << scene.buildMs;
            if (scene.sun.valid)
                out << " | " << DescribeSun(scene.sun);
            return out.str();
        }

        // Hands a finished build to the renderer (the S2 owner). Main thread only.
        std::shared_ptr<SurfaceCacheSceneBuild> Publish(ApplicationCore& app)
        {
            SurfaceCacheCommandState& state = State();
            if (!state.running) {
                std::lock_guard<std::mutex> lock(state.mutex);
                if (state.latest)
                    Internal::RendererAccess::Get(app).SetSurfaceCacheScene(std::move(state.latest));
                state.latest.reset();
            }
            return Internal::RendererAccess::Get(app).GetSurfaceCacheScene();
        }

        // Re-traces n evenly spaced sun-facing texels of the last bake on the CPU (brute force over
        // the build's own inputs) and counts where the GPU answer differs.
        std::string CheckSun(const SurfaceCacheSceneBuild& scene, uint32_t count)
        {
            const SC::SurfaceCacheSunLight& sun = scene.sun;
            const uint64_t facing = sun.litTexels + sun.shadowedTexels;
            if (facing == 0)
                return "ERR no texel faces the sun";
            const uint64_t stride = std::max<uint64_t>(1, facing / count);
            const auto t0 = std::chrono::steady_clock::now();
            uint64_t facingIndex = 0;
            uint32_t tested = 0, agree = 0, gpuShadowCpuLit = 0, gpuLitCpuShadow = 0, cpuLit = 0;
            std::vector<std::string> mismatches; // first few texel positions, world
            for (size_t c = 0; c < scene.build.cards.size() && tested < count; ++c) {
                const SC::MeshCard& card = scene.build.cards[c];
                for (uint32_t y = 0; y < card.height && tested < count; ++y) {
                    for (uint32_t x = 0; x < card.width && tested < count; ++x) {
                        const float value = sun.values[static_cast<size_t>(sun.cardOffset[c] + card.TexelIndex(x, y))];
                        float position[3];
                        float normal[3];
                        if (value == SC::SurfaceCacheSunLight::EMPTY
                            || !SC::CardTexelWorldSample(scene.inputs[card.input], card, x, y, position, normal))
                            continue;
                        const float ndotl = normal[0] * sun.toSun[0] + normal[1] * sun.toSun[1] + normal[2] * sun.toSun[2];
                        if (ndotl <= 0.0f)
                            continue;
                        if ((facingIndex++ % stride) != 0)
                            continue;
                        float origin[3];
                        for (int k = 0; k < 3; ++k)
                            origin[k] = position[k] + normal[k] * sun.settings.normalBias;
                        const bool cpu = SC::CpuRayReachesSky(scene.inputs, origin, sun.toSun, sun.settings.maxDistance);
                        const bool gpu = value > 0.0f;
                        ++tested;
                        cpuLit += cpu ? 1 : 0;
                        if (cpu == gpu) {
                            ++agree;
                            continue;
                        }
                        (cpu ? gpuShadowCpuLit : gpuLitCpuShadow) += 1;
                        if (mismatches.size() < 4) {
                            std::ostringstream at;
                            at << std::fixed << std::setprecision(2) << (cpu ? "gpuShadow@" : "gpuLit@")
                               << position[0] << "," << position[1] << "," << position[2];
                            mismatches.push_back(at.str());
                        }
                    }
                }
            }
            std::ostringstream out;
            out << std::fixed << std::setprecision(1) << "OK check tested=" << tested << " agree=" << agree
                << " cpuLit=" << cpuLit << " gpuShadowCpuLit=" << gpuShadowCpuLit
                << " gpuLitCpuShadow=" << gpuLitCpuShadow
                << " cpuMs=" << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
            for (const std::string& at : mismatches)
                out << " " << at;
            out << " (CPU sees only the build's inputs; the GPU BVH holds the whole scene)";
            return out.str();
        }

        std::string LightScene(ApplicationCore& app, const std::vector<std::string>& args)
        {
            if (!args.empty() && args[0] == "check") {
                std::map<std::string, std::string> values;
                if (!ParseKeyValues(std::vector<std::string>(args.begin() + 1, args.end()), { "n" }, values))
                    return "ERR usage: surfacecache light check [n=64]";
                uint32_t count = 64;
                if (values.count("n")) {
                    const std::optional<uint32_t> n = ParseUintInRange(values["n"], 1, 100000);
                    if (!n)
                        return "ERR n must be 1..100000";
                    count = *n;
                }
                const std::shared_ptr<SurfaceCacheSceneBuild> scene = Internal::RendererAccess::Get(app).GetSurfaceCacheScene();
                if (!scene || !scene->ok || !scene->sun.valid)
                    return "ERR no sun light baked; run `surfacecache light` first";
                return CheckSun(*scene, count);
            }

            std::map<std::string, std::string> values;
            if (!ParseKeyValues(args, { "bias", "dist" }, values))
                return "ERR usage: surfacecache light [bias=<world units>] [dist=<max ray length, 0 = auto>]";
            SC::SurfaceCacheSunSettings settings;
            if (values.count("bias")) {
                const std::optional<float> bias = ParseFloat(values["bias"]);
                if (!bias || *bias < 0.0f)
                    return "ERR bias must be >= 0";
                settings.normalBias = *bias;
            }
            if (values.count("dist")) {
                const std::optional<float> dist = ParseFloat(values["dist"]);
                if (!dist || *dist < 0.0f)
                    return "ERR dist must be >= 0";
                settings.maxDistance = *dist;
            }
            if (State().running)
                return "ERR a surface cache build is running";
            const std::shared_ptr<SurfaceCacheSceneBuild> scene = Publish(app);
            if (!scene || !scene->ok)
                return "ERR no finished surface cache build; run `surfacecache scene` first";
            bool pending = false;
            std::string error;
            if (!Internal::RendererAccess::Get(app).LightSurfaceCacheSun(settings, pending, error))
                return pending ? "OK pending " + error : "ERR " + error;
            return "OK " + DescribeSun(scene->sun);
        }

        std::string StartSceneBuild(ApplicationCore& app, const std::vector<std::string>& args)
        {
            SurfaceCacheCommandState& state = State();
            if (state.running)
                return "ERR a surface cache build is running; poll `surfacecache status`";

            std::map<std::string, std::string> values;
            if (!ParseKeyValues(args, { "tpu", "min", "max", "padding", "samples", "model" }, values))
                return "ERR usage: surfacecache scene [tpu=<texels per unit>] [min=N] [max=N] [padding=N] [samples=N] [model=<i>]";

            auto scene = std::make_shared<SurfaceCacheSceneBuild>();
            SC::MeshCardSettings& settings = scene->settings;
            if (values.count("tpu")) {
                const std::optional<float> tpu = ParsePositiveFloat(values["tpu"]);
                if (!tpu)
                    return "ERR tpu must be > 0";
                settings.texelsPerUnit = *tpu;
            }
            if (values.count("min")) {
                const std::optional<uint32_t> value = ParseUintInRange(values["min"], 1, 4096);
                if (!value)
                    return "ERR min must be 1..4096";
                settings.minResolution = *value;
            }
            if (values.count("max")) {
                const std::optional<uint32_t> value = ParseUintInRange(values["max"], 1, 4096);
                if (!value)
                    return "ERR max must be 1..4096";
                settings.maxResolution = *value;
            }
            if (settings.maxResolution < settings.minResolution)
                return "ERR max must be >= min";
            if (values.count("padding")) {
                const std::optional<uint32_t> value = ParseUintInRange(values["padding"], 0, 16);
                if (!value)
                    return "ERR padding must be 0..16";
                settings.padding = *value;
            }
            if (values.count("samples")) {
                const std::optional<uint32_t> value = ParseUintInRange(values["samples"], 1, 16);
                if (!value)
                    return "ERR samples must be 1..16 (subdivision n, n(n+1)/2 samples per triangle)";
                settings.coverageSubdivision = *value;
            }
            std::optional<uint32_t> onlyModel;
            const std::vector<StaticModel*> models = app.GetStaticModels();
            if (values.count("model")) {
                onlyModel = ParseUintInRange(values["model"], 0, models.empty() ? 0u : static_cast<uint32_t>(models.size() - 1));
                if (!onlyModel || models.empty())
                    return "ERR model index out of range";
            }

            // Snapshot on the main thread: world = local * instance * component (row vectors), as in
            // `lightmap scene`.
            for (size_t modelIndex = 0; modelIndex < models.size(); ++modelIndex) {
                if (!models[modelIndex] || (onlyModel && *onlyModel != modelIndex))
                    continue;
                const MeshComponent& component = models[modelIndex]->MeshComponentRef();
                const std::vector<MeshComponent::InstanceTransform>& instances = component.GetInstanceTransforms();
                const std::vector<MeshComponent::StaticMeshSource>& sources = component.GetStaticMeshSources();
                for (const MeshComponent::StaticMeshSource& source : sources) {
                    // Dynamic-vertex meshes are rewritten every frame; their CPU copy is not what is drawn.
                    if (!source.mesh || source.dynamicVertices || source.mesh->indices.empty())
                        continue;
                    const size_t placements = instances.empty() ? 1 : instances.size();
                    for (size_t instance = 0; instance < placements; ++instance) {
                        SC::MeshCardInput input;
                        input.mesh = source.mesh.get();
                        if (instances.empty()) {
                            Multiply(source.localTransform, component.GetModelMatrix(), input.objectToWorld);
                        }
                        else {
                            float localInstance[16];
                            Multiply(source.localTransform, instances[instance].data(), localInstance);
                            Multiply(localInstance, component.GetModelMatrix(), input.objectToWorld);
                        }
                        scene->meshes.push_back(source.mesh);
                        scene->inputs.push_back(input);
                        scene->triangles += source.mesh->indices.size() / 3;
                    }
                }
            }
            if (scene->inputs.empty())
                return "ERR no static meshes with indices";

            if (state.worker.joinable())
                state.worker.join();
            state.running = true;
            state.started = std::chrono::steady_clock::now();
            state.worker = std::thread(RunBuild, scene);

            std::ostringstream out;
            out << "OK started inputs=" << scene->inputs.size() << " tris=" << scene->triangles
                << " (poll `surfacecache status`)";
            return out.str();
        }

        uint32_t HashColor(uint32_t value)
        {
            value ^= value >> 16;
            value *= 0x7feb352du;
            value ^= value >> 15;
            value *= 0x846ca68bu;
            value ^= value >> 16;
            return value | 0x404040u; // keep every channel visibly above black
        }

        std::string WritePng(const SurfaceCacheSceneBuild& scene, const std::string& path, const std::string& mode)
        {
            const SC::MeshCardBuild& build = scene.build;
            const uint64_t width = build.pageWidth;
            const uint64_t height = build.pageHeight;
            if (width == 0 || height == 0 || width * height > (1ull << 28))
                return "ERR page too large for a PNG (" + std::to_string(width) + "x" + std::to_string(height) + ")";
            std::vector<uint8_t> bgra(static_cast<size_t>(width * height * 4), 0);
            for (size_t i = 3; i < bgra.size(); i += 4)
                bgra[i] = 255;

            for (size_t cardIndex = 0; cardIndex < build.cards.size(); ++cardIndex) {
                const SC::MeshCard& card = build.cards[cardIndex];
                const uint32_t color = HashColor(static_cast<uint32_t>(cardIndex) * 0x9e3779b9u + 1u);
                float maxDepth = 0.0f;
                for (size_t t = 0; t < card.depth.size(); ++t)
                    if (card.triangle[t] != SC::MeshCard::INVALID)
                        maxDepth = std::max(maxDepth, card.depth[t]);
                for (uint32_t y = 0; y < card.height; ++y) {
                    for (uint32_t x = 0; x < card.width; ++x) {
                        const size_t texel = card.TexelIndex(x, y);
                        uint8_t* px = &bgra[static_cast<size_t>(((card.atlasY + y) * width + card.atlasX + x) * 4)];
                        float rgb[3];
                        if (card.triangle[texel] == SC::MeshCard::INVALID) {
                            // Card texels that captured nothing: dark grey, so the card rectangle shows
                            // (dark blue in lit mode, where black means shadowed).
                            rgb[0] = rgb[1] = rgb[2] = 0.12f;
                            if (mode == "lit") {
                                rgb[0] = rgb[1] = 0.04f;
                                rgb[2] = 0.22f;
                            }
                        }
                        else if (mode == "lit") {
                            // max(N.L, 0) x sun visibility, gamma 2.2 for display.
                            const float value = scene.sun.values[static_cast<size_t>(scene.sun.cardOffset[cardIndex] + texel)];
                            rgb[0] = rgb[1] = rgb[2] = std::pow(std::max(value, 0.0f), 1.0f / 2.2f);
                        }
                        else if (mode == "card") {
                            rgb[0] = static_cast<float>((color >> 16) & 0xff) / 255.0f;
                            rgb[1] = static_cast<float>((color >> 8) & 0xff) / 255.0f;
                            rgb[2] = static_cast<float>(color & 0xff) / 255.0f;
                        }
                        else if (mode == "depth") {
                            // Near = white, far = dark, per card.
                            const float d = maxDepth > 0.0f ? card.depth[texel] / maxDepth : 0.0f;
                            rgb[0] = rgb[1] = rgb[2] = 1.0f - 0.8f * d;
                        }
                        else {
                            float n[3];
                            SC::WorldTriangleNormal(scene.inputs[card.input], card.triangle[texel], n);
                            for (int c = 0; c < 3; ++c)
                                rgb[c] = n[c] * 0.5f + 0.5f;
                        }
                        px[2] = static_cast<uint8_t>(std::clamp(rgb[0], 0.0f, 1.0f) * 255.0f + 0.5f);
                        px[1] = static_cast<uint8_t>(std::clamp(rgb[1], 0.0f, 1.0f) * 255.0f + 0.5f);
                        px[0] = static_cast<uint8_t>(std::clamp(rgb[2], 0.0f, 1.0f) * 255.0f + 0.5f);
                    }
                }
            }
            const std::wstring widePath(path.begin(), path.end());
            if (!Renderer::SavePngBgra8(widePath, bgra.data(), static_cast<uint32_t>(width), static_cast<uint32_t>(height)))
                return "ERR could not write " + path;
            return "OK wrote " + path + " " + std::to_string(width) + "x" + std::to_string(height);
        }
    }

    void RegisterSurfaceCacheCommands(DebugCommandRegistry& registry, ApplicationCore& app)
    {
        registry.Register("surfacecache", "selftest | scene [tpu= min= max= padding= samples= model=] | status | light [bias= dist=] | light check [n=64] | png <path> [normal|card|depth|lit] -Lumen-style mesh cards (6 local box faces per mesh) captured on the CPU and shelf-packed into one page (S1, scene runs on a thread; the renderer keeps the result); light bakes max(N.L,0) x sun visibility per texel with one SWRT shadow ray each (S2, DX12, submit + wait; returns `OK pending` while the SWRT BVH is being built, run it again). Nothing is drawn in the frame",
            [&app](const std::vector<std::string>& args) -> std::string {
                if (args.size() == 1 && args[0] == "selftest")
                    return SC::RunSurfaceCacheSelfTest();

                if (!args.empty() && args[0] == "scene")
                    return StartSceneBuild(app, std::vector<std::string>(args.begin() + 1, args.end()));

                if (!args.empty() && args[0] == "light")
                    return LightScene(app, std::vector<std::string>(args.begin() + 1, args.end()));

                SurfaceCacheCommandState& state = State();
                if (args.size() == 1 && args[0] == "status") {
                    if (state.running) {
                        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - state.started).count();
                        std::ostringstream out;
                        out << std::fixed << std::setprecision(1) << "OK running elapsedSec=" << seconds;
                        return out.str();
                    }
                    const std::shared_ptr<SurfaceCacheSceneBuild> scene = Publish(app);
                    if (!scene)
                        return "OK idle (no build yet)";
                    return Describe(*scene);
                }

                if ((args.size() == 2 || args.size() == 3) && args[0] == "png") {
                    const std::string mode = args.size() == 3 ? args[2] : "normal";
                    if (mode != "normal" && mode != "card" && mode != "depth" && mode != "lit")
                        return "ERR mode must be normal, card, depth or lit";
                    if (state.running)
                        return "ERR a surface cache build is running";
                    const std::shared_ptr<SurfaceCacheSceneBuild> scene = Publish(app);
                    if (!scene || !scene->ok)
                        return "ERR no finished surface cache build; run `surfacecache scene` first";
                    if (mode == "lit" && !scene->sun.valid)
                        return "ERR no sun light baked; run `surfacecache light` first";
                    return WritePng(*scene, args[1], mode);
                }

                return "ERR usage: surfacecache selftest | scene [tpu= min= max= padding= samples= model=] | status | light [bias= dist=] | light check [n=64] | png <path> [normal|card|depth|lit]";
            });
    }
}
