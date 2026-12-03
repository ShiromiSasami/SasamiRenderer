#pragma once

#include "Application/Debug/WindEffectsGpuStep.h"
#include "Application/Debug/WindEffectsSplatRenderer.h"
#include "Renderer/Voxel/WindDrivenParticles.h"
#include "Renderer/Voxel/WindEmitterSet.h"
#include "Renderer/Voxel/WindFireSpread.h"

#include <cstdint>
#include <iosfwd>
#include <string>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        enum class WindEffect : uint8_t
        {
            Smoke,
            Fire,
            Petals,
        };

        struct WindEffectSettings
        {
            // World position of the source. hasPosition=false: the surface point the main camera looks
            // at (an SDF ray along its forward axis), or 20 voxels ahead when the ray misses.
            bool hasPosition = false;
            float position[3] = { 0.0f, 0.0f, 0.0f };
            // Screen pixel (relative to the main viewport) whose camera ray picks the surface; used when
            // hasPosition is false. A miss is an error, unlike the camera-forward default.
            bool hasScreen = false;
            float screen[2] = { 0.0f, 0.0f };
            uint32_t count = 0;     // max particles; 0 = effect default
            float rate = -1.0f;     // smoke/petal spawn rate per source per second, fire smoke per burning cell; < 0 = default
                                    // (only the first source of an effect sets count and rate)
            float radius = -1.0f;   // fire only: max spread distance from any fire source, in voxels; 0 = unlimited,
                                    // < 0 = default (12); set by the first source like count and rate
        };

        // Smoke, fire spread and petal showers carried by the wind of WindFlowOverlay (which must be on).
        // Every frame, after WindFlowOverlay::Draw has advanced the wind clock, it steps the effects by the
        // same dt and draws them into ImGui's background draw list:
        //   smoke  - WindDrivenParticles with buoyancy, grey discs that grow and fade;
        //   fire   - WindFireSpread over the voxel surface. Each burning cell emits short-lived flame puffs
        //            (buoyant, wind-bent teardrop tongues coloured by a blackbody ramp, glow/body/core layers),
        //            embers (tiny bright streaks) and smoke above them; burnt cells stay as dark scorch marks;
        //   petals - WindDrivenParticles with gravity, flutter and spin, pink quads that flip.
        // Occlusion is the same per-point SDF ray as the tracers (voxel-accurate only). CPU only. When the
        // wind overlay is re-enabled or disabled (its Session() changes) every effect is cleared; when only
        // the field is swapped (stream window moved, Generation() changes) the effects keep running on the
        // new field (AdoptSwappedField).
        // Each effect can have several sources (Add, or a left click in the viewport while placement is
        // armed from the UI). Every source gets a marker and an arrow along the local wind, and Status()
        // reports, per source, how well its smoke/petals/burnt cells have drifted downwind.
        class WindEffectsOverlay
        {
        public:
            // 6c-2: steps smoke and petals on the GPU (WindEffectsGpuStep). Returns "OK ..." or "ERR ...".
            std::string SetGpu(ApplicationCore& app, bool on) { return m_gpuStep.Set(app, on); }
            bool IsGpu() const { return m_gpuStep.IsOn(); }
            // Iso-surface, scene-mesh and volume modes of the flames and smoke.
            WindEffectsSplatRenderer& Splat() { return m_splat; }

            // Returns "OK ..." or "ERR ...". Restarts the effect with this one source.
            std::string Start(ApplicationCore& app, WindEffect effect, const WindEffectSettings& settings);
            // Adds a source, starting the effect if it was off.
            std::string Add(ApplicationCore& app, WindEffect effect, const WindEffectSettings& settings);
            // Removes the newest source (smoke/petals stop emitting there; a fire keeps burning).
            std::string UndoLast(WindEffect effect);
            // Arms (or disarms) click placement in the viewport.
            void SetPlacement(bool armed, WindEffect effect) { m_placing = armed; m_placeEffect = effect; }
            bool IsPlacementArmed() const { return m_placing; }
            void Stop(WindEffect effect);
            void StopAll();
            bool IsActive(WindEffect effect) const;
            std::string Status(ApplicationCore& app) const;
            // Per fire source: downwind / upwind / side reach of the burnt + burning cells and the local wind
            // speed distribution at them (Renderer::Voxel::MeasureFireReach, 6a-5d). The reference wind is
            // `wind` when given, else the overlay's base wind. Returns "OK ..." or "ERR ...".
            std::string FireReach(ApplicationCore& app, const float* wind = nullptr) const;

            // Steps and draws; a no-op while every effect is off.
            void Draw(ApplicationCore& app);
            // Buttons for the Voxel / Wind tab.
            void DrawControls(ApplicationCore& app);

        private:
            bool ResolvePosition(ApplicationCore& app, const WindEffectSettings& settings, float outPosition[3], std::string& error) const;
            // Surface point under a viewport pixel (SDF ray from the main camera); false on a miss.
            bool PickSurface(ApplicationCore& app, float screenX, float screenY, float outPosition[3]) const;
            void HandlePlacementClick(ApplicationCore& app);
            // The wind overlay swapped its field within the same session (6b stage 3c): moves the fire CA
            // onto the new grid (WindFireSpread::Rebase) and re-uploads the GPU step's field.
            void AdoptSwappedField(ApplicationCore& app);
            Renderer::Voxel::WindEmitterSet& Sources(WindEffect effect);
            const Renderer::Voxel::WindEmitterSet& Sources(WindEffect effect) const;
            // Where a source's particles are born (and where its wind arrow is sampled), relative to the source.
            void EmitOffset(WindEffect effect, float outOffset[3]) const;
            void AppendSourceReport(std::ostringstream& out, WindEffect effect, const Renderer::Voxel::IWindVelocityField& field) const;
            void DrawSourceMarkers(const Renderer::Voxel::IWindVelocityField& field);
            void DrawSmoke(ApplicationCore& app, const Renderer::Voxel::WindDrivenParticles& smoke, float alphaScale);
            void DrawFire(ApplicationCore& app);
            void EmitFire(float dt);
            void DrawPetals(ApplicationCore& app);

            bool m_smokeOn = false;
            bool m_fireOn = false;
            bool m_petalsOn = false;
            uint64_t m_windGeneration = 0;
            uint64_t m_windSession = 0;
            uint64_t m_fieldSwaps = 0;              // AdoptSwappedField calls since construction
            uint32_t m_lastSwapFireKept = 0;        // burning + burnt cells carried by the last swap
            uint32_t m_lastSwapFireDropped = 0;     // ... and dropped (outside the new window)
            uint64_t m_frames = 0;
            bool m_placing = false;
            WindEffect m_placeEffect = WindEffect::Smoke;
            float m_smokeRate = 300.0f;             // per source per second
            float m_petalRate = 250.0f;
            float m_fireSmokeRate = 1.5f;           // per burning cell per second
            float m_fireSmokeCarry = 0.0f;
            float m_flameCarry = 0.0f;
            float m_emberCarry = 0.0f;
            float m_flameTime = 0.0f;               // seconds since the fire started, drives the tongue wobble
            float m_voxelSize = 1.0f;               // of the wind overlay, refreshed by Add and Draw
            float m_windSpeed = 0.0f;               // the overlay's wind speed, scales the marker arrows
            double m_lastStepMs = 0.0;
            double m_lastDrawMs = 0.0;
            uint32_t m_lastDrawn = 0;
            bool m_volumeDrawn = false;             // this frame's volume was built, DrawFire skips flame sprites
            std::string m_lastMessage;              // shown under the UI buttons
            Renderer::Voxel::WindDrivenParticles m_smoke;
            Renderer::Voxel::WindDrivenParticles m_fireSmoke;
            Renderer::Voxel::WindDrivenParticles m_flames;
            Renderer::Voxel::WindDrivenParticles m_embers;
            Renderer::Voxel::WindDrivenParticles m_petals;
            Renderer::Voxel::WindFireSpread m_fire;
            Renderer::Voxel::WindEmitterSet m_smokeSources;
            Renderer::Voxel::WindEmitterSet m_petalSources;
            Renderer::Voxel::WindEmitterSet m_fireSources;   // ignition points, for markers and the report
            Renderer::Voxel::WindDrivenParticles m_smokeSpawn;    // GPU step spawn scratch, cleared after every export
            Renderer::Voxel::WindDrivenParticles m_petalSpawn;
            WindEffectsSplatRenderer m_splat;
            // Last, so its destructor waits for the GPU and removes the frame hook first.
            WindEffectsGpuStep m_gpuStep;
        };
    }
}
namespace SasamiEngine { using namespace Application; }
