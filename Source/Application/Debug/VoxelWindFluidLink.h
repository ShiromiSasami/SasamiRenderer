#pragma once

#include "Renderer/Voxel/GpuWindFieldBuffers.h"

#include <cstdint>
#include <string>

namespace SasamiEngine::inline Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        // Hands the projected voxel wind of voxel.wind.overlay (WindFlowOverlay, project mode) to the
        // smoke sim and the water fog sheet: uploads ProjectedField() + Sdf() as GpuWindFieldBuffers
        // whenever WindFlowOverlay::Generation() changes and passes them to Renderer::SetVoxelWindField,
        // where they are ADDED to the ambient smoke.wind. Steady field only: no gusts (turb), and curl
        // mode has no projected field, so nothing is linked there. Ticked by ApplicationCore once per
        // frame on the main thread. Re-uploads wait for the GPU first (DX12 frees at once), like
        // ParticleCharacterOverlay::SyncGpuWindField. DX12 only.
        class VoxelWindFluidLink
        {
        public:
            void Tick(ApplicationCore& app);
            // Clears the renderer binding, waits for the GPU and frees the buffers.
            void Stop(ApplicationCore& app);

            bool IsEnabled() const { return m_enabled; }
            void SetEnabled(bool enabled) { m_enabled = enabled; }   // applied on the next Tick
            float Scale() const { return m_scale; }
            void SetScale(float scale) { m_scale = scale; }

            bool IsActive() const { return m_buffers.IsValid(); }
            // One line: enabled= active= scale= dims= voxel= generation= uploads= error=
            std::string Status() const;

        private:
            void PushBinding(ApplicationCore& app) const;

            bool m_enabled = true;
            float m_scale = 1.0f;
            Renderer::Voxel::GpuWindFieldBuffers m_buffers;
            uint64_t m_generation = UINT64_MAX;
            uint64_t m_failedGeneration = UINT64_MAX;   // generation whose upload failed
            uint64_t m_uploads = 0;
            std::string m_lastError;
        };
    }
}
