#include "Application/ApplicationCore.h"
#include "Renderer/Runtime/Renderer.h"

namespace SasamiEngine::Application::Runtime
{
    Renderer::Simulation::DynamicWindSources& ApplicationCore::GetDynamicWind()
    {
        return m_renderer->GetDynamicWind();
    }

    Renderer::Graphics::SmokeBuoyancyMode ApplicationCore::GetSmokeBuoyancyMode() const
    {
        return m_renderer->GetSmokeBuoyancyMode();
    }

    void ApplicationCore::SetSmokeBuoyancyMode(Renderer::Graphics::SmokeBuoyancyMode mode)
    {
        m_renderer->SetSmokeBuoyancyMode(mode);
    }

    bool ApplicationCore::GetSmokeEnabled() const
    {
        return m_renderer->GetSmokeEnabled();
    }

    void ApplicationCore::SetSmokeEnabled(bool enabled)
    {
        m_renderer->SetSmokeEnabled(enabled);
    }

    bool ApplicationCore::GetSmokeEmitterActive() const
    {
        return m_renderer->GetSmokeEmitterActive();
    }

    void ApplicationCore::SetSmokeEmitterActive(bool enabled)
    {
        m_renderer->SetSmokeEmitterActive(enabled);
    }

    float ApplicationCore::GetSmokeVorticity() const
    {
        return m_renderer->GetSmokeVorticity();
    }

    void ApplicationCore::SetSmokeVorticity(float value)
    {
        m_renderer->SetSmokeVorticity(value);
    }

    uint32_t ApplicationCore::GetSmokeJacobiIterations() const
    {
        return m_renderer->GetSmokeJacobiIterations();
    }

    void ApplicationCore::SetSmokeJacobiIterations(uint32_t iterations)
    {
        m_renderer->SetSmokeJacobiIterations(iterations);
    }

    float ApplicationCore::GetSmokeWindStrength() const
    {
        return m_renderer->GetSmokeWindStrength();
    }

    void ApplicationCore::GetSmokeWindVelocity(float velocity[3]) const
    {
        m_renderer->GetSmokeWindVelocity(velocity);
    }

    void ApplicationCore::SetSmokeWind(float x, float y, float z, float strength)
    {
        m_renderer->SetSmokeWind(x, y, z, strength);
    }

    uint32_t ApplicationCore::GetSmokeCountX() const
    {
        return m_renderer->GetSmokeCountX();
    }

    uint32_t ApplicationCore::GetSmokeCountY() const
    {
        return m_renderer->GetSmokeCountY();
    }

    uint32_t ApplicationCore::GetSmokeCountZ() const
    {
        return m_renderer->GetSmokeCountZ();
    }

    float ApplicationCore::GetSmokeCellSize() const
    {
        return m_renderer->GetSmokeCellSize();
    }

    float ApplicationCore::GetSmokeOriginX() const
    {
        return m_renderer->GetSmokeOriginX();
    }

    float ApplicationCore::GetSmokeOriginY() const
    {
        return m_renderer->GetSmokeOriginY();
    }

    float ApplicationCore::GetSmokeOriginZ() const
    {
        return m_renderer->GetSmokeOriginZ();
    }

    bool ApplicationCore::IsSmokeSolidActive() const
    {
        return m_renderer->IsSmokeSolidActive();
    }

    Renderer::Graphics::FluidCurrentSettings ApplicationCore::GetFluidCurrentSettings() const
    {
        return m_renderer->GetFluidCurrentSettings();
    }

    void ApplicationCore::SetFluidCurrentSettings(const Renderer::Graphics::FluidCurrentSettings& settings)
    {
        m_renderer->SetFluidCurrentSettings(settings);
    }

    Renderer::Graphics::FluidWindWaveSettings ApplicationCore::GetFluidWindWaveSettings() const
    {
        return m_renderer->GetFluidWindWaveSettings();
    }

    void ApplicationCore::SetFluidWindWaveSettings(const Renderer::Graphics::FluidWindWaveSettings& settings)
    {
        m_renderer->SetFluidWindWaveSettings(settings);
    }

    Renderer::Graphics::WaterFogSettings ApplicationCore::GetWaterFogSettings() const
    {
        return m_renderer->GetWaterFogSettings();
    }

    void ApplicationCore::SetWaterFogSettings(const Renderer::Graphics::WaterFogSettings& settings)
    {
        m_renderer->SetWaterFogSettings(settings);
    }

    float ApplicationCore::GetFluidCurrentScale() const
    {
        return m_renderer->GetFluidCurrentScale();
    }

    float ApplicationCore::GetFluidCellSize() const
    {
        return m_renderer->GetFluidCellSize();
    }

    uint32_t ApplicationCore::GetFluidCountX() const
    {
        return m_renderer->GetFluidCountX();
    }

    uint32_t ApplicationCore::GetFluidCountZ() const
    {
        return m_renderer->GetFluidCountZ();
    }

    float ApplicationCore::GetFluidOriginX() const
    {
        return m_renderer->GetFluidOriginX();
    }

    float ApplicationCore::GetFluidOriginZ() const
    {
        return m_renderer->GetFluidOriginZ();
    }

    void ApplicationCore::SampleFluidTargetCurrent(const Renderer::Simulation::DynamicWindSources& winds, const float ambient[3],
                                                   float scale, const float point[3], float out[3])
    {
        Renderer::FluidHeightfieldSim::TargetCurrent(winds, ambient, scale, point, out);
    }
}
