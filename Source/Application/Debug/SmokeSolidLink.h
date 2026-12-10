#pragma once

#include "Renderer/Voxel/DrawItemSnapshot.h"
#include "Renderer/Voxel/GpuSolidVoxelizer.h"
#include "Renderer/Voxel/GpuSurfaceVoxelizer.h"
#include "Renderer/Voxel/SceneVoxelization.h"
#include "Renderer/Voxel/SimGridSolidMask.h"

#include <cstdint>
#include <string>
#include <vector>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        // Keeps the smoke sim's solid obstacle mask (SmokeVolumeSim::SetSolidMask) in step with the
        // scene, behind smoke.solid. Two sources:
        //   Scene: resamples the latest voxel.scene grid onto the smoke cells (BuildSimGridSolidMask);
        //          rebuilt when voxel.scene / voxel.update produce a new Generation().
        //   Local: voxelizes only the smoke grid's box, one voxel per smoke cell (surface, or surface
        //          + crossing parity with `solid`), so walls are not widened by the whole-scene grid's
        //          coarse voxels; rebuilt when a draw item whose bounds reach the box moved or the item
        //          list changed (DrawItemSnapshot).
        // Both also rebuild when the smoke grid's size, origin or cell size changes, and push the
        // mask again whenever the sim dropped it (a resize drops it until the buffers are re-sized,
        // so a failed push is retried every frame). Rebuilds wait for the GPU, so they are logged
        // ("[SmokeSolid] ..."). Ticked once per frame on the main thread. DX12 only (the GPU
        // voxelizers and the smoke sim).
        class SmokeSolidLink
        {
        public:
            enum class Source : uint8_t { Scene, Local };

            // Takes effect on the next Tick. clearField: the first push after this clears the smoke.
            void Enable(Source source, Renderer::Voxel::VoxelFillMode localFill, bool clearField);
            // Stops following and removes the mask from the sim.
            void Disable(ApplicationCore& app);
            void Tick(ApplicationCore& app);

            bool IsEnabled() const { return m_enabled; }
            bool HasMask() const { return m_hasWords; }
            const std::string& LastError() const { return m_lastError; }
            // One line: enabled= source= fill= active= pending= grid= cell= voxel= cells= builds=
            // pushes= buildMs= leakRows= error=
            std::string Status(ApplicationCore& app) const;

        private:
            bool NeedsLocalRebuild(ApplicationCore& app) const;
            void Build(ApplicationCore& app, const Renderer::Voxel::SimGridDesc& sim, const char* reason);
            bool BuildLocal(ApplicationCore& app, const Renderer::Voxel::SimGridDesc& sim, std::string& outError);

            bool m_enabled = false;
            Source m_source = Source::Scene;
            Renderer::Voxel::VoxelFillMode m_localFill = Renderer::Voxel::VoxelFillMode::Surface;
            bool m_clearOnPush = true;

            // The mask for m_builtSim, and what it was built from.
            std::vector<uint32_t> m_words;
            bool m_hasWords = false;
            bool m_pushPending = false;
            Renderer::Voxel::SimGridDesc m_builtSim{};
            uint64_t m_builtGeneration = 0;          // Scene: voxel.scene generation used
            float m_builtVoxelSize = 0.0f;
            Renderer::Voxel::DrawItemSnapshot m_snapshot;   // Local: draw items at the last build
            // Local: a failed build is retried once the smoke grid changes, the scene moves again, or on Enable.
            bool m_buildFailed = false;

            uint64_t m_solidCells = 0;
            uint64_t m_leakRows = 0;
            double m_buildMs = 0.0;
            uint64_t m_builds = 0;
            uint64_t m_pushes = 0;
            std::string m_lastError;

            // Recreated when the renderer's device changes (they keep a raw device pointer).
            Renderer::RHI::IRHIDevice* m_voxelizerDevice = nullptr;
            Renderer::Voxel::GpuSurfaceVoxelizer m_surfaceVoxelizer;
            Renderer::Voxel::GpuSolidVoxelizer m_solidVoxelizer;
        };
    }
}
