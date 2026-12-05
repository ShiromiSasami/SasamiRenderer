#pragma once

#include "Renderer/Graphics/WaterAndAtmosphereSettings.h"

#include "Renderer/RHI/GraphicsDevice.h"
#include "Renderer/Passes/Core/IRenderPass.h"
#include "Renderer/Passes/Core/RenderPassSetupContext.h"
#include "Renderer/Scene/DynamicVertexRing.h"
#include "Renderer/Structures/Vertex.h"

#include <cstddef>
#include <cstdint>

namespace SasamiEngine::Renderer
{
    // Water shading constants; they ride in the camera CB extras (layout in OceanSurfaceRenderPass.cpp).
    using Renderer::Graphics::OceanSurfaceShading;

    // Per-pixel ripple normals on top of the mesh normal. The owner uploads a tiling slope field
    // (dh/dx, dh/dz per texel, resolution^2 float2, row-major in z) covering patchSize x patchSize metres;
    // the PS reads it at world xz. Where a texel is smaller than the pixel footprint the ripples fade out and
    // their slope variance goes into the glint roughness instead (Bruneton, Neyret & Holzschuch 2010).
    using Renderer::Graphics::OceanRippleParams;

    // Forward water pass for a CPU-animated ocean mesh (CinemaApp). Drawn after the opaque scene and the sky,
    // it reflects the Skybox pass's cubemap and reads the TransmissionSceneColor snapshot that FluidBackdropCopyRenderPass takes right before
    // "FluidSurface", so the owner inserts it after "FluidSurface". The vertex colour is not a colour:
    // r = foam 0..1, g = water depth to the sea bed (m), b = displaced height above the rest level (m).
    // Vertices go through a DynamicVertexRing, so the CPU never rewrites a copy an in-flight frame reads.
    // DX12-only in practice like FluidSurfaceRenderPass (inline root CBV through PushCameraCB).
    class OceanSurfaceRenderPass : public IRenderPass
    {
    public:
        std::string_view Tag()      const override { return "OceanSurface"; }
        std::string_view PhaseTag() const override { return "Scene"; }
        void BuildRequirements(RenderPassRequirementBuilder& builder) const override;
        void Setup(RenderGraphBuilder& builder) const override;
        bool Execute(const RenderPassContextView& context) const override;

        // Pipeline only; idempotent.
        bool Initialize(IRHIDevice& device);

        // Replaces the mesh: a static index buffer and kVertexSlots vertex copies. The GPU must be idle.
        bool SetMesh(IRHIDevice& device, const Vertex* vertices, size_t vertexCount,
                     const uint32_t* indices, size_t indexCount);
        // Writes every vertex into the next copy. `frame` must advance once per rendered frame.
        bool UpdateVertices(IRHIDevice& device, const Vertex* vertices, size_t vertexCount, uint64_t frame);
        // Copies what UpdateVertices wrote into the ring's GpuOnly copy (DynamicVertexRing::RecordCopies). Once
        // per frame, before the sea is drawn.
        void RecordVertexCopies(IRhiCommandEncoder& encoder) { m_ring.RecordCopies(encoder); }
        // Destroys the mesh buffers; the pipeline stays. The GPU must be idle.
        void ReleaseMesh(IRHIDevice& device);
        bool HasMesh() const { return m_indexCount != 0; }
        bool IsInitialized() const { return m_initialized; }

        void SetShading(const OceanSurfaceShading& shading) { m_shading = shading; }
        const OceanSurfaceShading& GetShading() const { return m_shading; }

        // Copies resolution^2 float2 slopes into the next ring slot (a second call in the same `frame`
        // rewrites the current one). resolution must be a power of two. A resolution change waits for the
        // GPU and recreates the slots.
        bool UpdateRipples(IRHIDevice& device, const float* slopes, uint32_t resolution, uint64_t frame);
        // Destroys the ripple slots. The GPU must be idle.
        void ReleaseRipples(IRHIDevice& device);
        void SetRippleParams(const OceanRippleParams& params) { m_rippleParams = params; }
        const OceanRippleParams& GetRippleParams() const { return m_rippleParams; }
        bool HasRipples() const { return m_rippleResolution != 0; }
        uint32_t RippleResolution() const { return m_rippleResolution; }
        // Slot the GPU reads this frame; 0 without a field.
        RhiGpuAddress CurrentRippleAddress() const { return m_rippleResolution != 0 ? m_rippleAddresses[m_rippleCurrent] : 0; }

    private:
        // More copies than frames the GPU can be behind (Renderer: back buffer count + 1).
        static constexpr uint32_t kVertexSlots = 4;

        bool CreatePipeline(IRHIDevice& device);

        RhiPipelineLayoutHandle m_pipelineLayout{};
        RhiPipelineHandle       m_pipeline{};
        // Encoder-bindable forms (id = native pointer) resolved from the created handles above.
        RhiPipelineLayoutHandle m_pipelineLayoutBindable{};
        RhiPipelineHandle       m_pipelineBindable{};

        DynamicVertexRing     m_ring;
        RhiBufferHandle       m_indexBuffer{};
        RhiIndexBufferBinding m_indexBinding{};
        uint32_t m_indexCount = 0;
        size_t   m_vertexCount = 0;

        OceanSurfaceShading m_shading;

        // Ripple slope field: CpuToGpu structured float2 buffers, read as an inline root SRV (t3).
        RhiBufferHandle   m_rippleSlots[kVertexSlots]{};
        RhiGpuAddress     m_rippleAddresses[kVertexSlots]{};   // resolved at creation; Execute has no device
        uint32_t          m_rippleCurrent = 0;
        uint32_t          m_rippleResolution = 0;   // 0 = no field uploaded
        uint64_t          m_rippleLastFrame = 0;
        bool              m_rippleWritten = false;
        OceanRippleParams m_rippleParams;

        bool m_initialized = false;
    };
}

// Same reason as the Foundation headers: the directive sits on
// SasamiEngine so that anything nested under it finds these names by enclosing-namespace lookup.
namespace SasamiEngine { using namespace Renderer; }
