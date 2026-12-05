#pragma once

#include "Renderer/Simulation/VoxelGridDesc.h"

#include "Application/Debug/ParticleCharacterModel.h"
#include "Application/Debug/ParticleCharacterSceneMesh.h"
#include "Application/Debug/ParticleSampleColors.h"
#include "Renderer/ParticleCharacter/GpuMolecularBodyStream.h"
#include "Renderer/ParticleCharacter/MolecularBody.h"
#include "Renderer/Voxel/GpuWindFieldBuffers.h"
#include "Renderer/ParticleCharacter/ShapeMatchingClusters.h"
#include "Renderer/Voxel/WindVelocityField.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer::ParticleCharacter
{
    class GpuMolecularBodyStream;
}

namespace SasamiEngine::Renderer::Voxel
{
    class SignedDistanceGrid;
    using Renderer::Simulation::VoxelGridDesc;
}

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        struct ParticleCharacterViewSettings
        {
            std::string model = "fox";
            uint32_t count = 8000;
            uint32_t clip = 0;
            float height = 1.5f;                       // world height the model is scaled to
            float at[3] = { 0.0f, 0.0f, 0.0f };        // feet centre in world space (floor = at[1])
            Renderer::ParticleCharacter::MolecularForce force = Renderer::ParticleCharacter::MolecularForce::Scatter;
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
            bool SetForce(Renderer::ParticleCharacter::MolecularForce force);
            Renderer::ParticleCharacter::MolecularForce Force() const { return m_view.force; }
            void SetBondGoal(float goal);
            float BondGoal() const { return m_body.BondGoal(); }
            // Stage 5a: MolecularBody::Hit in world space; at = null hits around the particles' centroid.
            // CPU step only (gpu=1 returns ERR). Returns "OK ..." or "ERR ...".
            std::string Hit(const float* at, float radius, float impulse, float regrow, float spread);
            // Stage 5b: casts a ray through view pixel (x, y) of the active view (top-left origin) and hits
            // around the first bonded particle it meets (PickParticleOnRay, a few pixels of tolerance).
            // Returns "ERR ..." when no particle lies under the pixel.
            std::string HitScreen(ApplicationCore& app, float x, float y, float radius, float impulse, float regrow,
                                  float spread);
            // Stage 5b: while armed, a left click in the view (not over ImGui) calls HitScreen with these
            // values; editor picking is held off while armed and running. Handled in Draw, so it works in every app.
            struct ClickHitSettings
            {
                float radius = 0.3f;
                float impulse = 2.0f;
                float regrow = 2.0f;
                float spread = 0.15f;
            };
            void SetClickToHit(bool armed) { m_clickArmed = armed; }
            bool ClickToHit() const { return m_clickArmed; }
            ClickHitSettings& ClickHit() { return m_clickHit; }
            const std::string& LastClickMessage() const { return m_lastClickMessage; }
            // Stage 5c: a sphere moving from `from` to `to` at `speed` m/s (MolecularBody::Collide with a
            // SweptSphereCollider each step): bonded particles it touches let go with its velocity plus
            // impulse along the normal and re-form after regrow s; loose particles are pushed out of it.
            // One sweep at a time (a new one replaces it). CPU step only.
            struct SweepSettings
            {
                float from[3] = { 0.0f, 0.0f, 0.0f };
                float to[3] = { 0.0f, 0.0f, 0.0f };
                float radius = 0.3f;
                float speed = 4.0f;
                float impulse = 1.0f;
                float regrow = 2.0f;
            };
            std::string StartSweep(const SweepSettings& settings);
            std::string StopSweep();
            // Stage 5c: collide with voxel.wind.overlay's SDF (the one Tick receives) every CPU step.
            // collision.release = touching bonded particles crumble; loose ones are always pushed out.
            std::string SetSdfCollision(bool on, const Renderer::ParticleCharacter::ParticleCollisionSettings& collision);
            bool SdfCollision() const { return m_sdfCollide; }
            const Renderer::ParticleCharacter::ParticleCollisionSettings& SdfCollisionSettings() const { return m_sdfCollision; }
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
            // it contains the particle, else from View().wind. sdf / sdfDesc (voxel.wind.overlay's, may be
            // null) are the obstacles of SetSdfCollision.
            void Tick(float deltaTime, const Renderer::Voxel::IWindVelocityField* field,
                      const Renderer::Voxel::SignedDistanceGrid* sdf = nullptr,
                      const Renderer::Voxel::VoxelGridDesc* sdfDesc = nullptr);
            // ImGui overlay callback.
            void Draw(ApplicationCore& app);

        private:
            void HandleHitClick(ApplicationCore& app);
            bool EvaluateWorldTargets(float t);
            void SampleAir(const Renderer::Voxel::IWindVelocityField* field);
            void CaptureHitChunks();
            void StepChunks(float dt);
            void StepCollisions(float dt, const Renderer::Voxel::SignedDistanceGrid* sdf,
                                const Renderer::Voxel::VoxelGridDesc* sdfDesc);
            void DrawSweep(ApplicationCore& app);
            void QueueGpuStep(float dt);
            void StopGpu();
            // gpu=1 Wind (2b-3a-2): keeps m_gpuField equal to WindFlowOverlay's projected field (re-uploaded
            // when its Generation() changes, released when it is gone). Waits for the GPU before replacing.
            void SyncGpuWindField();

            ParticleCharacterViewSettings m_view;
            std::unique_ptr<ParticleCharacterModel> m_model;
            Renderer::ParticleCharacter::MolecularBody m_body;
            Renderer::ParticleCharacter::MolecularBodySettings m_settings;
            std::vector<float> m_poseP;
            std::vector<float> m_poseN;
            std::vector<float> m_targets;   // world space, samples * 3
            std::vector<float> m_normals;   // samples * 3
            std::vector<uint32_t> m_sampleColors; // samples, IM_COL32 sRGB (stage 3a)
            ParticleCharacterSceneMesh m_sceneMesh;
            std::vector<uint32_t> m_meshColors;
            Renderer::ParticleCharacter::ShapeMatchingClusters m_chunks;
            std::vector<float> m_chunkGoals;
            // Stage 5d: m_chunks holds only the hit part (captured at m_body.HitSerial() == m_chunkHitSerial)
            // rather than the whole released body.
            bool m_chunksFromHit = false;
            uint32_t m_chunkHitSerial = 0;
            std::vector<uint8_t> m_chunkMask;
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
            std::unique_ptr<Renderer::ParticleCharacter::GpuMolecularBodyStream> m_gpuStream;
            ApplicationCore* m_hookApp = nullptr;   // app whose renderer holds the frame compute hook
            bool m_goalChangedSinceQueue = false;
            std::string m_gpuError;
            // gpu=1 status (stage 2b-3 c): every GPU_READBACK_INTERVAL queued steps the particles of that
            // step are read back; the targets queued with it are kept per readback slot for maxTargetDist.
            static constexpr uint32_t GPU_READBACK_INTERVAL = 8;
            void ReadGpuStats();
            uint64_t m_gpuQueued = 0;
            std::vector<float> m_readbackTargets[Renderer::ParticleCharacter::GpuMolecularBodyStream::READBACK_SLOTS];
            std::vector<Renderer::ParticleCharacter::MolecularParticleGpu> m_gpuReadback;
            bool m_gpuStatsValid = false;
            double m_gpuMeanBond = 0.0;
            float m_gpuMaxTargetDist = 0.0f;
            uint32_t m_gpuReleased = 0;
            uint64_t m_gpuFloorHits = 0;
            uint64_t m_gpuReadbackSequence = 0;
            Renderer::Voxel::GpuWindFieldBuffers m_gpuField;
            uint64_t m_gpuFieldGeneration = UINT64_MAX;
            uint64_t m_gpuFieldUploads = 0;
            float m_gpuRigidErr = -1.0f;            // from the latest readback, -1 = none
            std::vector<float> m_rigidPositions;
            ClickHitSettings m_clickHit;
            bool m_clickArmed = false;
            bool m_suppressingPicking = false;   // last value this overlay gave EditorWindows::SetPickingSuppressed
            std::string m_lastClickMessage;
            // Stage 5c.
            SweepSettings m_sweep;
            bool m_sweepActive = false;
            float m_sweepElapsed = 0.0f;
            float m_sweepDuration = 0.0f;
            float m_sweepCentre[3] = { 0.0f, 0.0f, 0.0f };
            uint64_t m_sweepTouched = 0;     // summed over the current sweep's steps
            uint64_t m_sweepReleased = 0;
            uint64_t m_sweepPushed = 0;
            bool m_sdfCollide = false;
            Renderer::ParticleCharacter::ParticleCollisionSettings m_sdfCollision;
            Renderer::ParticleCharacter::ParticleCollisionStats m_lastSdfStats;   // last CPU step
            uint64_t m_sdfReleased = 0;      // summed since SetSdfCollision(true)
            bool m_sdfAvailable = false;     // the last step had an SDF to collide with
        };

        const char* MolecularForceName(Renderer::ParticleCharacter::MolecularForce force);
        bool ParseMolecularForce(const std::string& text, Renderer::ParticleCharacter::MolecularForce& out);
    }
}
namespace SasamiEngine { using namespace Application; }
