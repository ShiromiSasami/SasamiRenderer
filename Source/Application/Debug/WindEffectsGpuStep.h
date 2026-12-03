#pragma once

#include "Renderer/Voxel/WindDrivenParticles.h"
#include "Renderer/Voxel/WindEmitterSet.h"

#include <cstdint>
#include <iosfwd>
#include <memory>
#include <string>
#include <vector>

namespace SasamiEngine::Renderer::RHI
{
    class IRhiCommandEncoder;
}

namespace SasamiEngine::Renderer::Voxel
{
    class GpuWindParticleStepper;
    class GpuWindParticleStream;
}

namespace SasamiEngine::Application
{
    namespace Runtime { class ApplicationCore; }
    using Runtime::ApplicationCore;

    namespace Debug
    {
        // 6c-2: steps WindEffectsOverlay's smoke and petals on the GPU inside the frame's command list (frame
        // compute hook, slot WindEffects; needs voxel.wind.overlay on mode=project). The CPU copy of each effect
        // is refreshed from a readback READ_LAG records old. Fire stays on the CPU.
        class WindEffectsGpuStep
        {
        public:
            enum class Stream : uint8_t { Smoke, Petals };

            WindEffectsGpuStep();
            ~WindEffectsGpuStep();

            // Returns "OK ..." or "ERR ...".
            std::string Set(ApplicationCore& app, bool on);
            bool IsOn() const { return m_on; }
            // Queues this frame's spawns of `sources` (emitted into the `spawner` scratch), sets the step params
            // and imports the latest readback into `particles`. Turns the GPU step off when the stream cannot be made.
            void Step(ApplicationCore& app, Stream stream, Renderer::Voxel::WindDrivenParticles& particles,
                      Renderer::Voxel::WindDrivenParticles& spawner, Renderer::Voxel::WindEmitterSet& sources,
                      float rate, float radius, const float offset[3], float voxelSize, float dt);
            // Frees one stream when its effect stops (waits for the GPU first).
            void Release(Stream stream);
            // The wind overlay swapped its field: re-uploads it, or turns the GPU step off when it is not projected.
            void AdoptSwappedField(ApplicationCore& app);
            void AppendStatus(std::ostream& out) const;

        private:
            std::unique_ptr<Renderer::Voxel::GpuWindParticleStream>& StreamOf(Stream stream);
            void Record(Renderer::RHI::IRhiCommandEncoder& encoder);
            // DX12 DestroyRhiResource frees at once, and the previous frames may still read these buffers.
            void WaitBeforeRelease();
            void RemoveHook();

            bool m_on = false;
            ApplicationCore* m_hookApp = nullptr;   // set while the frame compute hook is installed
            std::unique_ptr<Renderer::Voxel::GpuWindParticleStepper> m_stepper;
            std::unique_ptr<Renderer::Voxel::GpuWindParticleStream> m_smoke;
            std::unique_ptr<Renderer::Voxel::GpuWindParticleStream> m_petals;
            std::vector<Renderer::Voxel::WindParticleState> m_spawnStates;
            std::vector<Renderer::Voxel::WindParticleState> m_readback;
            std::string m_error;
        };
    }
}
namespace SasamiEngine { using namespace Application; }
