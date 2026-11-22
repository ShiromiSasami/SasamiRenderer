#pragma once

#include "AppFramework/Debug/ParticleCharacterModel.h"
#include "AppFramework/Debug/ParticleCharacterSceneMesh.h"
#include "AppFramework/Debug/ParticleSampleColors.h"
#include "Renderer/ParticleCharacter/GpuMolecularBodyStream.h"
#include "Renderer/ParticleCharacter/MolecularBody.h"
#include "Renderer/Voxel/GpuWindFieldBuffers.h"
#include "Renderer/ParticleCharacter/ShapeMatchingClusters.h"
#include "Renderer/Voxel/WindVelocityField.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace SasamiEngine::Render::ParticleCharacter
{
    class GpuMolecularBodyStream;
}

namespace SasamiEngine::App
{
    class ApplicationCore;

    namespace Debug
    {
        struct ParticleCharacterViewSettings
        {
            std::string model = "fox";
            uint32_t count = 8000;
            uint32_t clip = 0;
            float height = 1.5f;                       // world height the model is scaled to
            float at[3] = { 0.0f, 0.0f, 0.0f };        // feet centre in world space (floor = at[1])
            Render::ParticleCharacter::MolecularForce force = Render::ParticleCharacter::MolecularForce::Scatter;
            float cycle = 0.0f;                        // > 0: release / re-form every `cycle` seconds
            bool textureColor = false;                 // stage 3a: albedo texture at the sample uv (free particles cool)
            uint32_t even = 0;                         // stage 4: > 1 = count * even candidates thinned by sample elimination
            bool sceneMesh = false;                    // stage 2b-1: draw as lit octahedra in the frame instead of ImGui squares
            float meshRadius = 0.012f;                 // stage 2b-1: octahedron radius (m)
            float chunk = 0.0f;                        // stage 4b: shape-matching cell (m) while released, 0 = off
            float chunkStiffness = 0.5f;               // stage 4b: pull per step toward the cluster goals, (0, 1]
            float wind[3] = { 3.0f, 0.0f, 0.0f };      // stage 3b, mode=wind: air velocity (m/s) where no wind field covers a particle
            bool gpu = false;                          // stage 2b-2: step on the GPU and draw from its buffer (DX12, implies draw=mesh)
        };

        // pchar.view (particle character stage 1b): plays a baked VAT clip, steps a MolecularBody on its
        // surface samples (scaled into world space) and draws every particle as a small ImGui background
        // square, warm when bonded and cool when free. CPU only and main thread only. There is no depth
        // test: the points draw over the whole frame, scene geometry included.
        // gpu=1 (stage 2b-2, DX12 only): the body is stepped by GpuMolecularBodyStream in the frame's
        // command list (frame compute hook, slot ParticleCharacter) and the scene mesh draws straight from
        // its vertex buffer. The CPU only evaluates the pose and keeps the goal clock; Status reads bonds and
        // positions from a readback every GPU_READBACK_INTERVAL steps, a few frames late (stage 2b-3 c).
        // Wind there samples voxel.wind.overlay's projected field (+ its gusts when turb > 0) on the GPU
        // (mode=project; curl mode is not ported, the uniform wind is used outside the field); chunks run on the GPU too
        // (MolecularBodyChunk_CS, rest shape captured from the targets at release, 2b-3b).
        class ParticleCharacterOverlay
        {
        public:
            ParticleCharacterOverlay();
            ~ParticleCharacterOverlay();

            // Returns "OK ..." or "ERR ...". Loading blocks (sample + bake, a few hundred ms on Fox).
            std::string Start(ApplicationCore& app, const ParticleCharacterViewSettings& settings);
            std::string Stop();
            std::string Status() const;
            bool IsRunning() const { return m_model != nullptr; }

            // Always true.
            bool SetForce(Render::ParticleCharacter::MolecularForce force);
            Render::ParticleCharacter::MolecularForce Force() const { return m_view.force; }
            void SetBondGoal(float goal);
            float BondGoal() const { return m_body.BondGoal(); }
            void SetCycle(float seconds) { m_view.cycle = seconds > 0.0f ? seconds : 0.0f; m_sinceCycle = 0.0f; }
            float Cycle() const { return m_view.cycle; }
            void SetTextureColor(bool on) { m_view.textureColor = on; }
            const ParticleCharacterViewSettings& View() const { return m_view; }

            void SetSceneMesh(bool on) { m_view.sceneMesh = on || m_view.gpu; }
            // Once per frame after Tick: creates / removes / refreshes the scene mesh (stage 2b-1).
            void PushSceneMesh(ApplicationCore& app);

            void SetUniformWind(const float wind[3]) { for (int a = 0; a < 3; ++a) m_view.wind[a] = wind[a]; }

            // Once per frame: advances the clip and steps the body by dt (capped at 1/20 s). In Wind mode the
            // air velocity comes from `field` (voxel.wind.overlay's field, borrowed for this call only) where
            // it contains the particle, else from View().wind.
            void Tick(float deltaTime, const Render::Voxel::IWindVelocityField* field);
            // ImGui overlay callback.
            void Draw(ApplicationCore& app);

        private:
            bool EvaluateWorldTargets(float t);
            void SampleAir(const Render::Voxel::IWindVelocityField* field);
            void StepChunks(float dt);
            void QueueGpuStep(float dt);
            void StopGpu();
            // gpu=1 Wind (2b-3a-2): keeps m_gpuField equal to WindFlowOverlay's projected field (re-uploaded
            // when its Generation() changes, released when it is gone). Waits for the GPU before replacing.
            void SyncGpuWindField();

            ParticleCharacterViewSettings m_view;
            std::unique_ptr<ParticleCharacterModel> m_model;
            Render::ParticleCharacter::MolecularBody m_body;
            Render::ParticleCharacter::MolecularBodySettings m_settings;
            std::vector<float> m_poseP;
            std::vector<float> m_poseN;
            std::vector<float> m_targets;   // world space, samples * 3
            std::vector<float> m_normals;   // samples * 3
            std::vector<uint32_t> m_sampleColors; // samples, IM_COL32 sRGB (stage 3a)
            ParticleCharacterSceneMesh m_sceneMesh;
            std::vector<uint32_t> m_meshColors;
            Render::ParticleCharacter::ShapeMatchingClusters m_chunks;
            std::vector<float> m_chunkGoals;
            float m_lastChunkError = 0.0f;
            double m_lastChunkMs = 0.0;
            std::vector<float> m_air;       // samples * 3, air velocity at each particle (Wind mode)
            uint32_t m_lastFieldSamples = 0;   // particles whose air came from the field in the last Wind step
            uint32_t m_lastUniformSamples = 0; // ... and from View().wind
            ParticleSampleColorStats m_colorStats;
            float m_scale = 1.0f;
            float m_offset[3] = { 0.0f, 0.0f, 0.0f };  // world = model * m_scale + m_offset
            float m_time = 0.0f;
            float m_sinceCycle = 0.0f;
            double m_lastStepMs = 0.0;
            double m_lastDrawMs = 0.0;
            uint32_t m_lastDrawn = 0;
            std::unique_ptr<Render::ParticleCharacter::GpuMolecularBodyStream> m_gpuStream;
            ApplicationCore* m_hookApp = nullptr;   // app whose renderer holds the frame compute hook
            bool m_goalChangedSinceQueue = false;
            std::string m_gpuError;
            // gpu=1 status (stage 2b-3 c): every GPU_READBACK_INTERVAL queued steps the particles of that
            // step are read back; the targets queued with it are kept per readback slot for maxTargetDist.
            static constexpr uint32_t GPU_READBACK_INTERVAL = 8;
            void ReadGpuStats();
            uint64_t m_gpuQueued = 0;
            std::vector<float> m_readbackTargets[Render::ParticleCharacter::GpuMolecularBodyStream::READBACK_SLOTS];
            std::vector<Render::ParticleCharacter::MolecularParticleGpu> m_gpuReadback;
            bool m_gpuStatsValid = false;
            double m_gpuMeanBond = 0.0;
            float m_gpuMaxTargetDist = 0.0f;
            uint32_t m_gpuReleased = 0;
            uint64_t m_gpuFloorHits = 0;
            uint64_t m_gpuReadbackSequence = 0;
            Render::Voxel::GpuWindFieldBuffers m_gpuField;
            uint64_t m_gpuFieldGeneration = UINT64_MAX;
            uint64_t m_gpuFieldUploads = 0;
            float m_gpuRigidErr = -1.0f;            // from the latest readback, -1 = none
            std::vector<float> m_rigidPositions;
        };

        const char* MolecularForceName(Render::ParticleCharacter::MolecularForce force);
        bool ParseMolecularForce(const std::string& text, Render::ParticleCharacter::MolecularForce& out);
    }
}
namespace SasamiEngine { using namespace App; }
