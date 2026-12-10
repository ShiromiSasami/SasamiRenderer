#include "Application/Debug/WindEffectsGpuStep.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/WindFlowOverlay.h"
#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Runtime/Renderer.h"
#include "Renderer/Voxel/GpuWindParticleStepper.h"
#include "Renderer/Voxel/GpuWindParticleStream.h"
#include "Renderer/Voxel/ProjectedWindField.h"

#include <ostream>

namespace SasamiEngine::inline Application::Debug
{
    namespace
    {
        constexpr uint32_t GPU_CAPACITY = 32768;
        constexpr uint32_t GPU_MAX_SPAWN_PER_RECORD = 4096;
    }

    WindEffectsGpuStep::WindEffectsGpuStep() = default;

    WindEffectsGpuStep::~WindEffectsGpuStep()
    {
        WaitBeforeRelease();
        RemoveHook();
    }

    std::unique_ptr<Renderer::Voxel::GpuWindParticleStream>& WindEffectsGpuStep::StreamOf(Stream stream)
    {
        return stream == Stream::Smoke ? m_smoke : m_petals;
    }

    void WindEffectsGpuStep::WaitBeforeRelease()
    {
        if (m_hookApp && (m_stepper || m_smoke || m_petals)) {
            if (Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(*m_hookApp).GetRhiDevice()) {
                device->WaitForRhiIdle();
            }
        }
    }

    void WindEffectsGpuStep::RemoveHook()
    {
        if (m_hookApp) {
            Internal::RendererAccess::Get(*m_hookApp).SetFrameComputeHook(RenderEngine::FrameComputeHookSlot::WindEffects, nullptr);
            m_hookApp = nullptr;
        }
    }

    std::string WindEffectsGpuStep::Set(ApplicationCore& app, bool on)
    {
        if (!on) {
            WaitBeforeRelease();
            RemoveHook();
            m_on = false;
            m_smoke.reset();
            m_petals.reset();
            m_stepper.reset();
            return "OK gpu=0";
        }
        WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        const Renderer::Voxel::ProjectedWindField* projected = wind.ProjectedField();
        if (!projected || !wind.Sdf()) {
            return "ERR gpu needs voxel.wind.overlay on mode=project";
        }
        Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();
        if (!device) {
            return "ERR no RHI device";
        }
        WaitBeforeRelease();
        RemoveHook();
        m_smoke.reset();
        m_petals.reset();
        auto stepper = std::make_unique<Renderer::Voxel::GpuWindParticleStepper>();
        std::string error;
        if (!stepper->Initialize(*device, error) || !stepper->UploadField(*wind.Sdf(), projected->Grid(), wind.Desc(), error)) {
            m_error = error;
            m_on = false;
            return "ERR " + error;
        }
        m_stepper = std::move(stepper);
        m_error.clear();
        m_hookApp = &app;
        Internal::RendererAccess::Get(app).SetFrameComputeHook(RenderEngine::FrameComputeHookSlot::WindEffects, [this](Renderer::RHI::IRhiCommandEncoder& encoder) { Record(encoder); });
        m_on = true;
        return "OK gpu=1 capacity=" + std::to_string(GPU_CAPACITY) + " maxSpawnPerRecord=" + std::to_string(GPU_MAX_SPAWN_PER_RECORD);
    }

    void WindEffectsGpuStep::Record(Renderer::RHI::IRhiCommandEncoder& encoder)
    {
        if (!m_on || !m_stepper) {
            return;
        }
        std::string error;
        for (const auto* owned : { &m_smoke, &m_petals }) {
            Renderer::Voxel::GpuWindParticleStream* stream = owned->get();
            if (stream && stream->HasParams() && !stream->Record(encoder, *m_stepper, error)) {
                m_error = error;
            }
        }
    }

    void WindEffectsGpuStep::Step(ApplicationCore& app, Stream which, Renderer::Voxel::WindDrivenParticles& particles,
                                  Renderer::Voxel::WindDrivenParticles& spawner, Renderer::Voxel::WindEmitterSet& sources,
                                  float rate, float radius, const float offset[3], float voxelSize, float dt)
    {
        std::unique_ptr<Renderer::Voxel::GpuWindParticleStream>& stream = StreamOf(which);
        if (!stream) {
            auto created = std::make_unique<Renderer::Voxel::GpuWindParticleStream>();
            Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();
            std::string error;
            if (!device || !created->Initialize(*device, GPU_CAPACITY, GPU_MAX_SPAWN_PER_RECORD, error)) {
                m_error = device ? error : "no RHI device";
                Set(app, false);
                return;
            }
            stream = std::move(created);
        }
        spawner.ClearParticles();
        sources.Emit(spawner, rate, dt, offset, radius);
        spawner.ExportStates(m_spawnStates);
        stream->QueueSpawn(m_spawnStates.data(), static_cast<uint32_t>(m_spawnStates.size()));
        const WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        Renderer::Voxel::WindParticleStepParams params = Renderer::Voxel::MakeWindParticleStepParams(particles.Settings(), voxelSize, dt);
        // The field buffers hold neither the run-time sources nor the wind outside a stream window.
        Renderer::Voxel::SetWindParticleRuntimeWind(params, wind.IsStreamWindow() ? wind.WindVector() : nullptr,
                                                    wind.DynamicWind(), true);
        stream->SetParams(m_stepper->MakeGpuParams(params, stream->Capacity(), wind.GustSettings()));
        if (stream->ReadLatest(m_readback)) {
            particles.ImportStates(m_readback);
        }
    }

    void WindEffectsGpuStep::Release(Stream which)
    {
        WaitBeforeRelease();
        StreamOf(which).reset();
    }

    void WindEffectsGpuStep::AdoptSwappedField(ApplicationCore& app)
    {
        if (!m_on || !m_stepper) {
            return;
        }
        const WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
        const Renderer::Voxel::ProjectedWindField* projected = wind.ProjectedField();
        std::string error = "the new wind field is not projected";
        // UploadField replaces buffers the previous frames may still read.
        WaitBeforeRelease();
        if (!projected || !wind.Sdf() || !m_stepper->UploadField(*wind.Sdf(), projected->Grid(), wind.Desc(), error)) {
            m_error = error;
            Set(app, false);
        }
    }

    void WindEffectsGpuStep::AppendStatus(std::ostream& out) const
    {
        out << " gpu=" << (m_on ? 1 : 0);
        if (m_on) {
            const uint64_t smokeRecords = m_smoke ? m_smoke->RecordCount() : 0;
            const uint64_t petalRecords = m_petals ? m_petals->RecordCount() : 0;
            const uint64_t dropped = (m_smoke ? m_smoke->DroppedSpawns() : 0) + (m_petals ? m_petals->DroppedSpawns() : 0);
            out << " gpuRecords=" << smokeRecords << "," << petalRecords << " gpuDropped=" << dropped;
            for (const auto* stream : { m_smoke.get(), m_petals.get() }) {
                if (stream) {
                    out << " [queued=" << stream->QueuedSpawns() << " reads=" << stream->ReadCount()
                        << " readAlive=" << stream->LastReadAlive() << " dt=" << stream->Params().dt
                        << " n=" << stream->Params().particleCount << " gusts=" << stream->Params().useGusts
                        << " keepOutside=" << stream->Params().keepOutside << " sources=" << stream->Params().sourceCount << "]";
                }
            }
        }
        if (!m_error.empty()) {
            out << " gpuErr=" << m_error;
        }
    }
}
