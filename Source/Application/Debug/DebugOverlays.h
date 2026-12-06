#pragma once

#include <memory>

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        class VoxelOccupancyViewer;
        class WindFlowOverlay;
        class WindEffectsOverlay;
        class FrameRecorder;
        class VoxelStreamOverlay;
        class ParticleCharacterOverlay;
        class SmokeSurfaceOverlay;
        class VoxelWindFluidLink;
        class SmokeSolidLink;

        // Owns the debug overlays ApplicationCore hosts (voxel viewer, wind, stream, particle
        // character, smoke surface, voxel wind -> fluid link, frame recorder) and runs their
        // per-frame work, so ApplicationCore holds one member instead of eight. Main thread only.
        class DebugOverlays
        {
        public:
            DebugOverlays();
            ~DebugOverlays();
            DebugOverlays(const DebugOverlays&) = delete;
            DebugOverlays& operator=(const DebugOverlays&) = delete;

            // Registers the ImGui draws. ImGuiCoordinator::Shutdown drops every overlay, so this
            // runs on each renderer init, before the editor's own overlays.
            void RegisterDraws(ApplicationCore& app);
            // After the frame's debug commands, so debug.record start/stop take effect on this frame.
            void Tick(ApplicationCore& app, float deltaTime);
            // Stops the worker threads and frees the GPU bindings; called from ~ApplicationCore.
            void Stop(ApplicationCore& app);

            VoxelOccupancyViewer& GetVoxelViewer() { return *m_voxelViewer; }
            WindFlowOverlay& GetWindFlowOverlay() { return *m_windFlowOverlay; }
            // Smoke / fire / petals carried by the wind overlay's field (voxel.wind.fx).
            WindEffectsOverlay& GetWindEffectsOverlay() { return *m_windEffectsOverlay; }
            // PNG-sequence recorder behind debug.record.
            FrameRecorder& GetFrameRecorder() { return *m_frameRecorder; }
            // Camera-centred voxel chunk streaming behind voxel.stream.
            VoxelStreamOverlay& GetVoxelStreamOverlay() { return *m_voxelStreamOverlay; }
            ParticleCharacterOverlay& GetParticleCharacterOverlay() { return *m_particleCharacterOverlay; }
            // Live smoke iso-surface behind smoke.mesh live.
            SmokeSurfaceOverlay& GetSmokeSurfaceOverlay() { return *m_smokeSurfaceOverlay; }
            // Projected voxel wind -> smoke / water fog (Renderer::SetVoxelWindField).
            VoxelWindFluidLink& GetVoxelWindFluidLink() { return *m_voxelWindFluidLink; }
            // Scene obstacles -> smoke solid mask, following grid and scene changes (smoke.solid).
            SmokeSolidLink& GetSmokeSolidLink() { return *m_smokeSolidLink; }

        private:
            std::unique_ptr<VoxelOccupancyViewer> m_voxelViewer;
            std::unique_ptr<WindFlowOverlay> m_windFlowOverlay;
            std::unique_ptr<WindEffectsOverlay> m_windEffectsOverlay;
            std::unique_ptr<FrameRecorder> m_frameRecorder;
            std::unique_ptr<VoxelStreamOverlay> m_voxelStreamOverlay;
            std::unique_ptr<ParticleCharacterOverlay> m_particleCharacterOverlay;
            std::unique_ptr<SmokeSurfaceOverlay> m_smokeSurfaceOverlay;
            std::unique_ptr<VoxelWindFluidLink> m_voxelWindFluidLink;
            std::unique_ptr<SmokeSolidLink> m_smokeSolidLink;
        };
    }
}
