#include "Application/Debug/ParticleCharacterModel.h"

#include "Application/ApplicationResourcePaths.h"
#include "Common/Tools/ScopedPerfTimer.h"

#include <chrono>
#include <cmath>

namespace SasamiEngine::Application::Debug
{
    namespace
    {
        using Common::Performance::MillisecondsSince;
    }

    const char* ParticleCharacterModelPath(const std::string& model)
    {
        if (model == "fox") {
            return "Models/Fox/Fox.gltf";
        }
        if (model == "vroid") {
            return "Models/VRoidAvatarSampleD/AvatarSample_D.glb";
        }
        return nullptr;
    }

    bool LoadParticleCharacterModel(const std::string& model, uint32_t count, uint32_t seed, uint32_t clip,
                                    ParticleCharacterModel& out, std::string& error, uint32_t evenFactor)
    {
        const char* relative = ParticleCharacterModelPath(model);
        if (!relative) {
            error = "unknown model " + model;
            return false;
        }
        const std::string path = ApplicationResourcePaths::ResolveAssetPathString(relative);
        if (!LoadGLTFSkinned(path, out.data)) {
            error = "load failed " + path;
            return false;
        }

        auto start = std::chrono::steady_clock::now();
        std::string sampleError;
        const bool even = evenFactor > 1;
        const uint32_t drawCount = even ? count * evenFactor : count;
        if (!Renderer::ParticleCharacter::SampleSkinnedSurface(out.data.meshes, drawCount, seed, out.set, sampleError)) {
            error = "sample: " + sampleError;
            return false;
        }
        std::vector<float> bind;
        for (const Renderer::SkinnedMesh& mesh : out.data.meshes) {
            for (const Renderer::SkinnedVertex& vertex : mesh.vertices) {
                bind.insert(bind.end(), vertex.position, vertex.position + 3);
            }
        }
        if (even) {
            Renderer::ParticleCharacter::SurfaceSampleSet kept;
            if (!Renderer::ParticleCharacter::EliminateSamples(out.set, bind.data(), count, kept, out.elimination,
                                                             sampleError)) {
                error = "eliminate: " + sampleError;
                return false;
            }
            out.set = std::move(kept);
            out.evenFactor = evenFactor;
        }
        out.sampleMs = MillisecondsSince(start);
        const float spacing = static_cast<float>(std::sqrt(out.set.totalArea / (2.0 * std::sqrt(3.0) * count)));
        Renderer::ParticleCharacter::NearestNeighbourStats(out.set, bind.data(), 4.0f * spacing, out.nnMean, out.nnMin);

        Renderer::Crowd::VatBakeDesc desc;
        desc.mode = Renderer::Crowd::VatMode::Vertex;
        desc.sampleRate = 30.0f;
        desc.clipIndices = { static_cast<int>(clip) };
        // A model without clips (the VRoid glb has none) gets one empty clip: every bone keeps its bind
        // local TRS, so the VAT is a single bind-pose frame and the body stands still.
        if (out.data.animations.empty() && clip == 0) {
            Renderer::SkeletonAnimation bindPose;
            bindPose.name = "bind pose";
            out.data.animations.push_back(bindPose);
            out.bindPoseOnly = true;
        }
        start = std::chrono::steady_clock::now();
        std::string bakeError;
        if (!Renderer::Crowd::BakeVat(out.data.meshes, out.data.skeleton, out.data.animations, desc, out.baked, bakeError)) {
            error = "bake: " + bakeError;
            return false;
        }
        out.bakeMs = MillisecondsSince(start);
        if (out.baked.clips.empty() || out.baked.vertexCount != out.set.vertexCount) {
            error = "bake: vertex count mismatch";
            return false;
        }
        out.clipDuration = out.baked.clips[0].durationSec;
        return true;
    }

    bool EvaluateParticleCharacterPose(const ParticleCharacterModel& model, float t,
                                       std::vector<float>& positions, std::vector<float>& normals)
    {
        positions.resize(static_cast<size_t>(model.baked.vertexCount) * 3);
        normals.resize(static_cast<size_t>(model.baked.vertexCount) * 3);
        uint32_t vertexIndex = 0;
        for (const Renderer::SkinnedMesh& mesh : model.data.meshes) {
            for (const Renderer::SkinnedVertex& vertex : mesh.vertices) {
                if (vertexIndex >= model.baked.vertexCount
                    || !Renderer::Crowd::SampleVatVertex(model.baked, 0, t, vertexIndex, vertex,
                                                       &positions[static_cast<size_t>(vertexIndex) * 3],
                                                       &normals[static_cast<size_t>(vertexIndex) * 3])) {
                    return false;
                }
                ++vertexIndex;
            }
        }
        return vertexIndex == model.baked.vertexCount;
    }
}
