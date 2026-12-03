#pragma once

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"

#include <cstdint>

namespace SasamiEngine::Renderer
{
    class FluidHeightfieldSim;

    // Debug view of the heightfield water: one small sphere per simulation cell, placed at the
    // cell's simulated surface point and coloured by its vertical velocity or its height
    // (blue = negative, white = 0, red = positive). The same pattern as DebugProbeGridRenderPass:
    // an instanced sphere whose VS reads the GPU state buffer directly, so it shows exactly what
    // the next FluidSurface draw reads (no readback).
    //
    // Disabled by default. Enable via Renderer::SetFluidDebugParticlesEnabled(true).
    class FluidDebugParticlesRenderPass : public IRenderPass
    {
    public:
        enum class ColorMode : uint32_t
        {
            Velocity = 0,  // vertical velocity of the wave equation (state .y)
            Height   = 1,  // height above the rest surface (state .x)
        };

        std::string_view Tag()      const override { return "FluidDebugParticles"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        bool Initialize(IRHIDevice& device);

        // Pointer must remain valid for the lifetime of this node.
        void SetFluidSim(const FluidHeightfieldSim* sim) { m_fluidSim = sim; }

        bool IsInitialized() const { return m_initialized; }
        bool IsEnabled()     const { return m_enabled; }
        void SetEnabled(bool e)    { m_enabled = e; }

        // Sphere radius as a fraction of the cell size (0.5 = neighbouring spheres touch).
        float GetRadiusScale() const { return m_radiusScale; }
        void  SetRadiusScale(float s);
        // Value that maps to full red / blue: m/s for the velocity mode, m for the height mode.
        float GetVelocityRange() const { return m_velocityRange; }
        void  SetVelocityRange(float r);
        float GetHeightRange() const { return m_heightRange; }
        void  SetHeightRange(float r);
        // Vertical exaggeration of the displayed height (1 = true height).
        float GetHeightScale() const { return m_heightScale; }
        void  SetHeightScale(float s);
        ColorMode GetColorMode() const { return m_colorMode; }
        void      SetColorMode(ColorMode m) { m_colorMode = m; }

    private:
        bool CreatePipeline(IRHIDevice& device);
        bool CreateSphereMesh(IRHIDevice& device);

        RhiPipelineLayoutHandle m_pipelineLayout{};
        RhiPipelineHandle       m_pipeline{};
        // Encoder-bindable forms (id = native pointer) resolved from the created handles above.
        RhiPipelineLayoutHandle m_pipelineLayoutBindable{};
        RhiPipelineHandle       m_pipelineBindable{};

        RhiBufferHandle        m_sphereVB{};
        RhiVertexBufferBinding m_sphereVbBinding{};
        uint32_t               m_sphereVertexCount = 0u;

        const FluidHeightfieldSim* m_fluidSim = nullptr;
        float     m_radiusScale   = 0.3f;
        float     m_velocityRange = 1.0f;
        float     m_heightRange   = 0.1f;
        float     m_heightScale   = 1.0f;
        ColorMode m_colorMode     = ColorMode::Velocity;
        bool      m_initialized   = false;
        bool      m_enabled       = false;  // Off by default
    };
}

namespace SasamiEngine { using namespace Renderer; }
