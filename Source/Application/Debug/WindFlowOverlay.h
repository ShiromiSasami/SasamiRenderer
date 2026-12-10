#pragma once

#include "Renderer/Voxel/AsyncWindowProjection.h"
#include "Renderer/Voxel/DynamicWindAugmentedField.h"
#include "Renderer/Voxel/GustedWindField.h"
#include "Renderer/Voxel/ProjectedWindField.h"
#include "Renderer/Voxel/SdfWindField.h"
#include "Renderer/Voxel/SignedDistanceGrid.h"
#include "Renderer/Voxel/WindParticleSystem.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class VoxelStreamOverlay;

        struct WindFlowOverlaySettings
        {
            uint32_t count = 2000;
            bool projectMode = true;
            float wind[3] = { 0.0f, 0.0f, 0.0f };   // m/s; zero picks extent / 10 along +x at Enable
            float turbulence = -1.0f;               // < 0 picks the mode default (curl 0.3, project 0)
            float timeScale = 1.0f;                 // simulated seconds per real second
            bool occlude = true;                    // hide particles behind voxel solids (one SDF ray each)
            bool dashed = true;                     // dashes anchored to each particle, so they flow with it
            uint32_t micSlabs = 8;                  // PressureProjectionSettings::micSlabs (Bistro 128: 973 -> 423 ms build)
            Renderer::Voxel::PressurePreconditioner preconditioner = Renderer::Voxel::PressurePreconditioner::Mic0;
            // false: keep the field and its clock running but neither step nor draw the tracers
            // (WindEffectsOverlay still uses the field).
            bool tracers = true;
            // true (source=stream, the default; project mode only): the field covers the voxel.stream
            // window around the camera instead of the voxel.scene grid, and is re-projected on the
            // JobSystem whenever the camera chunk changes (6b stage 3b). The first projection runs on
            // the JobSystem too, so Enable returns at once and Field() stays null until it lands.
            // false (source=scene): the field is built synchronously from the latest voxel.scene grid.
            bool streamWindow = true;
            // Used when voxel.stream is not running: Enable starts it with these settings (plus an
            // extra box around the camera, see VoxelChunkStreamerSettings::hasExtraBounds) and Disable
            // stops it again. A running voxel.stream is used as is (it needs sdf=A).
            uint32_t streamChunkVoxels = 32;
            float streamVoxelSize = 0.5f;
            uint32_t streamRadius = 1;
            uint32_t streamSdfApron = 4;
            // Project mode: keep the unit-wind basis (ProjectedWindBasis, three solves) of the grid / every
            // stream window, so SetWind composes the new field without PCG. Each projection then takes
            // about three times as long (axis solves are warm started from the previous window's basis).
            bool windBasis = false;
        };

        // Wind tracer particles drawn over the normal scene (Discord request, 2026-10-22). Builds the
        // wind field (by default on the camera-centred voxel.stream window, else from the latest
        // voxel.scene grid), then every frame advects the particles by the frame time and draws their
        // trails as lines into ImGui's background draw list, projected with the main camera. That is
        // backend independent but has no depth buffer: occlusion is a CPU sphere trace against the voxel
        // SDF from the camera to each particle head, so it is as coarse as the voxel grid. Main thread
        // only; Draw is registered as an ImGuiCoordinator overlay, and the stream window is advanced
        // from Draw, so it does not move while the UI is hidden.
        class WindFlowOverlay
        {
        public:
            // Builds the field and spawns the particles. Returns "OK ..." or "ERR ...".
            std::string Enable(ApplicationCore& app, const WindFlowOverlaySettings& settings);
            // Also stops voxel.stream when Enable started it.
            void Disable();
            // Changes the uniform wind of a running project-mode overlay without resetting the tracers or
            // voxel.stream. With the basis (windBasis) the field is composed at once (no PCG); without it
            // source=scene re-solves synchronously (warm started) and source=stream re-projects the current
            // window in the background (the old field stays until it lands). Bumps Generation() whenever the
            // field is replaced. Returns "OK ..." or "ERR ...".
            std::string SetWind(const float wind[3]);
            bool IsEnabled() const { return m_enabled; }
            // Enabled and the field exists (false while the first stream window is still loading / projecting).
            bool HasField() const { return m_enabled && (m_projected || m_curl); }
            bool IsStreamWindow() const { return m_enabled && m_settings.streamWindow; }
            std::string Status() const;

            void Draw(ApplicationCore& app);

            // Borrowed by WindEffectsOverlay. Field()/Sdf()/Occupancy() are null until HasField() and
            // change on every Enable/Disable, stream-window swap and SetWind field replacement, which bump Generation().
            // Includes the run-time wind sources when SetDynamicWind() was given a list (CPU users only:
            // the GPU copies of the field, GpuWindFieldBuffers, take ProjectedField() and do not see them).
            const Renderer::Voxel::IWindVelocityField* Field() const { return HasField() ? &SteppingField() : nullptr; }
            // Run-time wind sources added on top of the voxel field for the tracers and Field() (W-4);
            // null = none. The list must outlive the overlay or be reset to null first.
            void SetDynamicWind(const Renderer::DynamicWindSources* winds) { m_dynamicWind = winds; }
            const Renderer::DynamicWindSources* DynamicWind() const { return m_dynamicWind; }
            const Renderer::Voxel::SignedDistanceGrid* Sdf() const { return HasField() ? &ActiveSdf() : nullptr; }
            // Surface occupancy of the field's grid (the stream window's, or the copy of voxel.scene taken
            // at Enable); same desc as Desc().
            const Renderer::Voxel::OccupancyBitGrid* Occupancy() const;
            // The steady projected field without gusts; null in curl mode or while disabled.
            const Renderer::Voxel::ProjectedWindField* ProjectedField() const { return m_enabled ? m_projected.get() : nullptr; }
            // Settings (time included) of the gust noise added on top of ProjectedField() when turb > 0, else null.
            const Renderer::Voxel::SdfWindSettings* GustSettings() const
            {
                return m_enabled && m_gustNoise ? &m_gustNoise->Settings() : nullptr;
            }
            const Renderer::Voxel::VoxelGridDesc& Desc() const { return m_desc; }
            const float* WindVector() const { return m_settings.wind; }
            float WindSpeed() const { return m_windSpeed; }
            // Sim seconds Draw advanced this frame (0 when paused or disabled); overlays drawn after it step by the same dt.
            float FrameDt() const { return m_lastDt; }
            uint64_t Generation() const { return m_generation; }
            // Changes on Enable/Disable only, not on stream-window swaps (6b stage 3c) or SetWind: users that keep
            // world-space state (WindEffectsOverlay) survive a swap and re-read the new field instead.
            uint64_t Session() const { return m_session; }
            void SetTracersVisible(bool visible) { m_settings.tracers = visible; }
            bool TracersVisible() const { return m_settings.tracers; }
            // Draw cost knobs that apply without rebuilding the field (Wind tab, 2026-12-06). Dashes take ~6x the
            // ImGui vertices of plain lines (FluidApp default scene, 2000 tracers: 193k vs 31k, drawMs 4.2 vs 0.9).
            void SetDashed(bool dashed) { m_settings.dashed = dashed; }
            // Respawns the tracers with count particles; before the first field lands only the count is kept.
            void SetTracerCount(uint32_t count);
            // Copies the current tracer draw choices (kept after Disable) into settings, so a re-Enable keeps them.
            void CopyTracerSettings(WindFlowOverlaySettings& settings) const
            {
                settings.count = m_settings.count;
                settings.dashed = m_settings.dashed;
                settings.occlude = m_settings.occlude;
                settings.tracers = m_settings.tracers;
            }
            // Tracer style / count / occlusion controls, placed by WindEffectsOverlay::DrawControls.
            void DrawTracerControls();

        private:
            const Renderer::Voxel::IWindVelocityField& ActiveField() const;
            // ActiveField() plus m_dynamicWind when set.
            const Renderer::Voxel::IWindVelocityField& SteppingField() const;
            // m_field, or the stream window's clamped SDF.
            const Renderer::Voxel::SignedDistanceGrid& ActiveSdf() const;
            // (Re)creates the gust noise on ActiveSdf() and m_projected when turbulence > 0.
            void BuildGusts();
            // Drops the gusts (they reference the old field), installs field, rebuilds the gusts and bumps Generation().
            void ReplaceProjectedField(std::unique_ptr<Renderer::Voxel::ProjectedWindField> field);
            // Installs a projected window as the active field and bumps Generation().
            void InstallStreamWindow(Renderer::Voxel::ProjectedWindowField&& result);
            // Collects a finished background projection, or kicks one when the camera chunk changed (or,
            // before the first field, as soon as the window's chunks are loaded).
            void UpdateStreamWindow(ApplicationCore& app);
            // Spawns the tracers on the field installed first.
            void ResetParticles();
            // Disable without touching voxel.stream.
            void ResetState();
            static double NowSeconds();
            static uint32_t StreamApron(const WindFlowOverlaySettings& settings);

            bool m_enabled = false;
            WindFlowOverlaySettings m_settings;
            Renderer::Voxel::VoxelGridDesc m_desc;
            float m_windSpeed = 0.0f;
            float m_maxStep = 0.0f;
            float m_time = 0.0f;
            float m_lastDt = 0.0f;
            uint64_t m_generation = 0;
            uint64_t m_session = 0;
            uint64_t m_frames = 0;
            double m_lastStepMs = 0.0;
            double m_lastDrawMs = 0.0;
            uint32_t m_lastVisible = 0;
            uint32_t m_lastVertices = 0;
            // Per-frame screen trail of every particle (TRAIL_LENGTH xy pairs each) and how many of
            // its points are drawable (0 = culled or occluded); filled in parallel, drawn serially.
            std::vector<float> m_screenXy;
            std::vector<uint8_t> m_screenPoints;
            // The fields keep references into m_field / m_streamWindow->sdf, so those are heap-held and destroyed last.
            std::unique_ptr<Renderer::Voxel::SignedDistanceGrid> m_field;
            std::unique_ptr<Renderer::Voxel::OccupancyBitGrid> m_sceneGrid;   // source=scene: voxel.scene grid at Enable
            std::unique_ptr<Renderer::Voxel::StreamedVoxelWindow> m_streamWindow;
            Renderer::Voxel::SdfWindSettings m_gustSettings;
            Renderer::Voxel::ProjectedWindSettings m_projectSettings;
            // Stream window state (streamWindow only).
            int32_t m_streamCentre[3] = { 0, 0, 0 };
            uint64_t m_streamRebuilds = 0;
            uint64_t m_streamWarmCells = 0;
            uint32_t m_streamMissing = 0;      // chunks not loaded at the last assembly attempt
            double m_streamAssembleMs = 0.0;   // main thread
            double m_streamProjectMs = 0.0;    // on the worker
            double m_enableSeconds = 0.0;      // steady_clock at Enable, for the first field's latency
            double m_firstFieldMs = -1.0;      // Enable -> first stream field installed (-1 = not yet)
            // Non-null when Enable started voxel.stream itself; Disable stops it.
            VoxelStreamOverlay* m_ownedStream = nullptr;
            std::unique_ptr<Renderer::Voxel::SdfWindField> m_curl;
            std::unique_ptr<Renderer::Voxel::ProjectedWindField> m_projected;
            // Unit-wind basis of m_projected's grid (windBasis only; null until the first field lands).
            std::unique_ptr<Renderer::Voxel::ProjectedWindBasis> m_basis;
            double m_basisBuildMs = 0.0;
            // Wind the in-flight stream job was kicked with; compared at install against the current wind.
            float m_jobWind[3] = { 0.0f, 0.0f, 0.0f };
            // source=stream without the basis: the current window must be re-projected for a new wind.
            bool m_reprojectPending = false;
            uint64_t m_windChanges = 0;
            const char* m_lastWindChange = "none";   // compose | solve | async
            double m_lastWindChangeMs = 0.0;
            uint32_t m_lastWindChangeIters = 0;
            std::unique_ptr<Renderer::Voxel::SdfWindField> m_gustNoise;
            std::unique_ptr<Renderer::Voxel::GustedWindField> m_gusted;
            Renderer::Voxel::WindParticleSystem m_particles;
            const Renderer::DynamicWindSources* m_dynamicWind = nullptr;
            // Re-pointed at ActiveField() on every SteppingField() call, since the active field changes
            // with gusts and stream-window swaps.
            mutable Renderer::Voxel::DynamicWindAugmentedField m_augmented;
            // Declared last so its destructor waits for the job before the fields go away.
            Renderer::Voxel::AsyncWindowProjection m_async;
        };
    }
}
