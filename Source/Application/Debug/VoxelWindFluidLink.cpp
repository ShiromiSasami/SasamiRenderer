#include "Application/Debug/VoxelWindFluidLink.h"
#include "Application/Tools/AppTools.h"
#include "Application/Debug/DebugOverlays.h"
#include "Application/Internal/RendererAccess.h"

#include "Application/ApplicationCore.h"
#include "Application/Debug/RemoteControl/DebugCommandArgs.h"
#include "Application/Debug/WindFlowOverlay.h"
#include "Renderer/Fluid/VoxelWindFieldBinding.h"
#include "Renderer/Runtime/Renderer.h"

#include <sstream>

namespace SasamiEngine::inline Application
{
    namespace Debug
    {
        void VoxelWindFluidLink::Tick(ApplicationCore& app)
        {
            WindFlowOverlay& wind = Tools::GetDebugOverlays(app).GetWindFlowOverlay();
            const auto* projected = wind.ProjectedField();
            const auto* sdf = wind.Sdf();
            const bool want = m_enabled && projected && sdf;

            if (want && m_buffers.IsValid() && m_generation == wind.Generation()) {
                PushBinding(app);
                return;
            }
            if (!want && !m_buffers.IsValid()) {
                return;
            }
            // A failed upload is retried only once the overlay produces a new field.
            if (want && !m_buffers.IsValid() && m_failedGeneration == wind.Generation()) {
                return;
            }

            Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();
            if (!device) {
                return;
            }

            if (m_buffers.IsValid()) {
                Internal::RendererAccess::Get(app).ClearVoxelWindField();
                device->WaitForRhiIdle();
                m_buffers.Release();
            }
            m_generation = UINT64_MAX;
            if (!want) {
                return;
            }

            std::string error;
            if (!m_buffers.Upload(*device, *sdf, projected->Grid(), wind.Desc(), error)) {
                m_lastError = error;
                m_failedGeneration = wind.Generation();
                return;
            }
            m_lastError.clear();
            m_failedGeneration = UINT64_MAX;
            m_generation = wind.Generation();
            ++m_uploads;
            PushBinding(app);
        }

        void VoxelWindFluidLink::Stop(ApplicationCore& app)
        {
            if (m_buffers.IsValid()) {
                Internal::RendererAccess::Get(app).ClearVoxelWindField();
                if (Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice()) {
                    device->WaitForRhiIdle();
                }
                m_buffers.Release();
            }
            m_generation = UINT64_MAX;
        }

        void VoxelWindFluidLink::PushBinding(ApplicationCore& app) const
        {
            const Renderer::Voxel::VoxelGridDesc& desc = m_buffers.Desc();
            Renderer::VoxelWindFieldBinding binding;
            for (uint32_t i = 0; i < 4u; ++i) {
                binding.buffers[i] = m_buffers.Address(i);
            }
            for (int i = 0; i < 3; ++i) {
                binding.origin[i] = desc.origin[i];
            }
            binding.voxelSize = desc.voxelSize;
            binding.dims[0] = desc.dimX;
            binding.dims[1] = desc.dimY;
            binding.dims[2] = desc.dimZ;
            binding.scale = m_scale;
            Internal::RendererAccess::Get(app).SetVoxelWindField(binding);
        }

        std::string VoxelWindFluidLink::Status() const
        {
            const bool active = m_buffers.IsValid();
            std::ostringstream out;
            out << "OK enabled=" << (m_enabled ? 1 : 0)
                << " active=" << (active ? 1 : 0)
                << " scale=" << FormatFloat(m_scale);
            if (active) {
                const Renderer::Voxel::VoxelGridDesc& desc = m_buffers.Desc();
                out << " dims=" << desc.dimX << "x" << desc.dimY << "x" << desc.dimZ
                    << " voxel=" << FormatFloat(desc.voxelSize);
            } else {
                out << " dims=0x0x0 voxel=0";
            }
            out << " generation=" << (m_generation == UINT64_MAX ? 0ull : static_cast<unsigned long long>(m_generation))
                << " uploads=" << m_uploads
                << " error=" << (m_lastError.empty() ? "none" : m_lastError);
            return out.str();
        }
    }
}
