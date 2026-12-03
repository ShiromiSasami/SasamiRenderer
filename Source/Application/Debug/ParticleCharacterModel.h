#pragma once

#include "Application/Loader/ModelLoader.h"
#include "Renderer/Crowd/VatAnimation.h"
#include "Renderer/ParticleCharacter/SampleElimination.h"
#include "Renderer/ParticleCharacter/SurfaceSampleSet.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::Application::Debug
{
    // Asset path (relative to Assets/) of a particle-character test model: "fox" or "vroid"; null otherwise.
    const char* ParticleCharacterModelPath(const std::string& model);

    // A skinned model, its surface samples and one Vertex-mode VAT clip, shared by pchar.bake / pchar.sim
    // and the pchar.view overlay.
    struct ParticleCharacterModel
    {
        SkinnedModelData data;
        Renderer::Crowd::VatBakedAnimation baked;
        Renderer::ParticleCharacter::SurfaceSampleSet set;
        double sampleMs = 0.0;
        double bakeMs = 0.0;
        float clipDuration = 0.0f;
        bool bindPoseOnly = false;   // the model had no clips: one bind-pose frame was baked instead
        uint32_t evenFactor = 0;   // 0 = plain random samples; else count * evenFactor candidates were eliminated
        Renderer::ParticleCharacter::SampleEliminationStats elimination;
        float nnMean = 0.0f;       // bind-pose nearest-neighbour distance of the samples (model units)
        float nnMin = 0.0f;
    };

    // evenFactor > 1: draw count * evenFactor random candidates and thin them to `count` with weighted
    // sample elimination (stage 4, Yuksel 2015), which spaces the particles evenly. 0 or 1 = random only.
    bool LoadParticleCharacterModel(const std::string& model, uint32_t count, uint32_t seed, uint32_t clip,
                                    ParticleCharacterModel& out, std::string& error, uint32_t evenFactor = 0);

    // Packed stride-3 position / normal of every concatenated vertex at playback time t of the baked clip
    // (SampleVatVertex wraps t over the clip).
    bool EvaluateParticleCharacterPose(const ParticleCharacterModel& model, float t,
                                       std::vector<float>& positions, std::vector<float>& normals);
}

namespace SasamiEngine { using namespace Application; }
