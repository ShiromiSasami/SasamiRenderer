#include "Renderer/Passes/Particles/GaussianSplatRenderPass.h"

import Sasami.Common;
#include "Renderer/Particles/GaussianSplatCloud.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include <chrono>
#include <cstring>
#include <iterator>
#include <string>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        // GaussianSplat_VS `Splat`; 48 bytes.
        struct SplatGpu
        {
            float position[3];
            float opacity;
            float covariance[6];    // xx xy xz yy yz zz, engine frame
            float pad[2];
        };
        static_assert(sizeof(SplatGpu) == 48, "SplatGpu must match GaussianSplat_VS");

        double MillisecondsSince(std::chrono::steady_clock::time_point start)
        {
            return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }

        RhiBufferDesc StructuredDesc(uint64_t bytes, uint32_t stride, RhiMemoryUsage memory)
        {
            RhiBufferDesc desc{};
            desc.sizeInBytes = bytes;
            desc.strideInBytes = stride;
            desc.usage = RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured;
            desc.memoryUsage = memory;
            desc.initialState = RhiResourceState::ShaderResource;
            return desc;
        }
    }

    void GaussianSplatRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireCameraPV();
        builder.RequireCameraPos();
        builder.RequireFrameConstants();
    }

    void GaussianSplatRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        builder.UseDepthTarget("SceneDepth");
        builder.DependsOnPrevious();
    }

    // Camera CB (GaussianSplat_VS): viewProj; world unused; extra0 = (viewport w, h, splat count, SH coefficients
    // per channel); extra1.xyz = camera position; extra2.x = SH stride in uints.
    bool GaussianSplatRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (!m_initialized || m_stats.count == 0 || !m_orderValid) {
            return true;
        }
        if (!context.IsSatisfied()) {
            DebugLog("GaussianSplatRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        const RhiViewport* viewport = reinterpret_cast<const RhiViewport*>(inputs.execution.viewport);
        if (!viewport) {
            return false;
        }

        auto* enc = inputs.execution.commandEncoder;
        enc->SetGraphicsPipelineLayout(m_pipelineLayoutBindable);
        enc->SetGraphicsPipeline(m_pipelineBindable);
        enc->SetViewports(viewport, 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleStrip);

        static const float kIdentity[16] = { 1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1 };
        const float* cameraPos = inputs.camera.pos;
        const float extra0[4] = { viewport->width, viewport->height, float(m_stats.count),
                                  float((m_stats.shDegree + 1) * (m_stats.shDegree + 1)) };
        const float extra1[4] = { cameraPos ? cameraPos[0] : 0.0f, cameraPos ? cameraPos[1] : 0.0f,
                                  cameraPos ? cameraPos[2] : 0.0f, 0.0f };
        const float extra2[4] = { float(m_shStrideUints), 0.0f, 0.0f, 0.0f };
        const RhiGpuAddress cameraCbGpu = inputs.execution.frameConstants->PushCameraCB(
            inputs.camera.pv, kIdentity, extra0, extra1, extra2);
        if (cameraCbGpu == 0) {
            DebugLog("GaussianSplatRenderPass::Execute: PushCameraCB returned 0.\n");
            return false;
        }
        enc->SetGraphicsConstantBufferView(0, cameraCbGpu);
        enc->SetGraphicsShaderResourceView(1, m_splatGpu);
        enc->SetGraphicsShaderResourceView(2, m_shGpu);
        enc->SetGraphicsShaderResourceView(3, m_orderGpu[m_orderSlot]);
        enc->Draw({ 4u, m_stats.count, 0u, 0u });
        return true;
    }

    bool GaussianSplatRenderPass::Initialize(IRHIDevice& device)
    {
        if (m_initialized) {
            return true;
        }
        if (!CreatePipeline(device)) {
            DebugLog("GaussianSplatRenderPass::Initialize: CreatePipeline failed.\n");
            return false;
        }
        m_initialized = true;
        return true;
    }

    bool GaussianSplatRenderPass::SetSplats(IRHIDevice& device, const GaussianSplatData& data, std::string& error)
    {
        Release(device);
        const auto start = std::chrono::steady_clock::now();
        if (data.count == 0) {
            error = "no splats";
            return false;
        }
        const uint32_t coefficients = data.ShCoefficients();
        const uint32_t strideUints = (coefficients * 3 + 1) / 2;

        std::vector<SplatGpu> splats(data.count);
        for (uint32_t i = 0; i < data.count; ++i) {
            SplatGpu& s = splats[i];
            std::memcpy(s.position, &data.positions[size_t(i) * 3], sizeof(s.position));
            s.opacity = data.opacities[i];
            std::memcpy(s.covariance, &data.covariances[size_t(i) * 6], sizeof(s.covariance));
            s.pad[0] = s.pad[1] = 0.0f;
        }
        // SH as halves, two per uint (low half first), coefficient-major RGB like GaussianSplatData::sh.
        std::vector<uint32_t> sh(size_t(data.count) * strideUints, 0u);
        for (uint32_t i = 0; i < data.count; ++i) {
            const float* src = &data.sh[size_t(i) * coefficients * 3];
            uint32_t* dst = &sh[size_t(i) * strideUints];
            for (uint32_t k = 0; k < coefficients * 3; ++k) {
                dst[k / 2] |= uint32_t(SasamiEngine::Common::Math::FloatToHalf(src[k])) << ((k & 1) * 16);
            }
        }

        m_splatBuffer = device.CreateRhiBuffer(
            StructuredDesc(uint64_t(splats.size()) * sizeof(SplatGpu), sizeof(SplatGpu), RhiMemoryUsage::GpuOnly),
            splats.data());
        m_shBuffer = device.CreateRhiBuffer(
            StructuredDesc(uint64_t(sh.size()) * sizeof(uint32_t), sizeof(uint32_t), RhiMemoryUsage::GpuOnly),
            sh.data());
        bool ok = m_splatBuffer.IsValid() && m_shBuffer.IsValid();
        for (RhiBufferHandle& order : m_orderBuffers) {
            if (ok) {
                order = device.CreateRhiBuffer(
                    StructuredDesc(uint64_t(data.count) * sizeof(uint32_t), sizeof(uint32_t), RhiMemoryUsage::CpuToGpu),
                    nullptr);
                ok = order.IsValid();
            }
        }
        if (!ok) {
            Release(device);
            error = "buffer creation failed (" + std::to_string(data.count) + " splats)";
            return false;
        }
        // Inline root SRVs need GPU virtual addresses, which only the DX12 device hands out.
        m_splatGpu = device.GetRhiBufferGpuAddress(m_splatBuffer);
        m_shGpu = device.GetRhiBufferGpuAddress(m_shBuffer);
        for (uint32_t s = 0; s < kOrderSlots; ++s) {
            m_orderGpu[s] = device.GetRhiBufferGpuAddress(m_orderBuffers[s]);
            ok = ok && m_orderGpu[s] != 0;
        }
        if (!ok || m_splatGpu == 0 || m_shGpu == 0) {
            Release(device);
            error = "this backend has no buffer GPU addresses; Gaussian splats are DX12 only";
            return false;
        }

        m_positions = data.positions;
        m_shStrideUints = strideUints;
        m_stats.count = data.count;
        m_stats.shDegree = data.shDegree;
        m_stats.uploadMs = MillisecondsSince(start);
        return true;
    }

    void GaussianSplatRenderPass::PrepareFrame(IRHIDevice& device, const float viewProj[16], uint64_t frame)
    {
        if (m_stats.count == 0 || !viewProj) {
            return;
        }
        if (m_orderValid && std::memcmp(viewProj, m_sortedViewProj, sizeof(m_sortedViewProj)) == 0) {
            return;     // the slot written last still holds this order
        }
        const auto start = std::chrono::steady_clock::now();
        SortGaussianSplatsBackToFront(m_positions.data(), m_stats.count, viewProj, m_order, m_sortScratch);
        // A new frame takes the next slot; the GPU may still read the previous ones (up to kOrderSlots - 1 frames).
        if (frame != m_orderFrame) {
            m_orderSlot = (m_orderSlot + 1) % kOrderSlots;
            m_orderFrame = frame;
        }
        if (!device.UpdateRhiBuffer(m_orderBuffers[m_orderSlot], 0, m_order.data(),
                                    uint64_t(m_order.size()) * sizeof(uint32_t))) {
            DebugLog("GaussianSplatRenderPass::PrepareFrame: order upload failed.\n");
            m_orderValid = false;
            return;
        }
        std::memcpy(m_sortedViewProj, viewProj, sizeof(m_sortedViewProj));
        m_orderValid = true;
        m_stats.lastSortMs = MillisecondsSince(start);
        ++m_stats.sorts;
    }

    void GaussianSplatRenderPass::Release(IRHIDevice& device)
    {
        for (RhiBufferHandle* buffer : { &m_splatBuffer, &m_shBuffer, &m_orderBuffers[0], &m_orderBuffers[1],
                                         &m_orderBuffers[2], &m_orderBuffers[3] }) {
            if (buffer->IsValid()) {
                device.DestroyRhiResource(*buffer);
            }
            *buffer = {};
        }
        static_assert(kOrderSlots == 4, "Release lists every order slot");
        m_splatGpu = m_shGpu = 0;
        for (RhiGpuAddress& address : m_orderGpu) {
            address = 0;
        }
        m_positions.clear();
        m_positions.shrink_to_fit();
        m_order.clear();
        m_sortScratch.clear();
        m_orderValid = false;
        m_orderFrame = UINT64_MAX;
        m_shStrideUints = 0;
        m_stats = Stats{};
    }

    bool GaussianSplatRenderPass::CreatePipeline(IRHIDevice& device)
    {
        RhiBindingRangeDesc bindings[4]{};
        bindings[0].type = RhiBindingType::ConstantBuffer;
        bindings[0].visibility = RhiShaderStageFlags::All;
        bindings[0].baseRegister = 0; // b0 - camera CB
        bindings[0].inlineRootDescriptor = true;
        for (uint32_t t = 0; t < 3; ++t) {  // t0 splats, t1 SH, t2 order
            bindings[1 + t].type = RhiBindingType::ShaderResource;
            bindings[1 + t].visibility = RhiShaderStageFlags::Vertex;
            bindings[1 + t].baseRegister = t;
            bindings[1 + t].inlineRootDescriptor = true;
        }

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = static_cast<uint32_t>(std::size(bindings));
        layoutDesc.allowInputAssembler = true;
        m_pipelineLayout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!m_pipelineLayout.IsValid()) {
            DebugLog("GaussianSplatRenderPass: CreateRhiPipelineLayout failed.\n");
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        std::string vsTarget, psTarget;
        ShaderCompilationService::ResolveEffectiveVsPsTargets(device.GetDevice(), "6_6", vsTarget, psTarget);
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("GaussianSplatRenderPass", L"Particles/GaussianSplat_VS.hlsl", "VSMain", vsTarget.c_str(), vsBytecode)) {
            DebugLog("GaussianSplatRenderPass: VS compilation failed.\n");
            return false;
        }
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("GaussianSplatRenderPass", L"Particles/GaussianSplat_PS.hlsl", "PSMain", psTarget.c_str(), psBytecode)) {
            DebugLog("GaussianSplatRenderPass: PS compilation failed.\n");
            return false;
        }

        RhiShaderModuleDesc shaders[2]{};
        shaders[0].bytecode = vsBytecode.data();
        shaders[0].bytecodeSize = vsBytecode.size();
        shaders[0].entryPoint = "VSMain";
        shaders[0].stage = RhiShaderStageFlags::Vertex;
        shaders[1].bytecode = psBytecode.data();
        shaders[1].bytecodeSize = psBytecode.size();
        shaders[1].entryPoint = "PSMain";
        shaders[1].stage = RhiShaderStageFlags::Pixel;

        const RhiFormat colorFormat = RhiFormat::R16G16B16A16Float; // SceneColor is HDR
        RhiGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.layout = m_pipelineLayout;
        pipelineDesc.shaders = shaders;
        pipelineDesc.shaderCount = static_cast<uint32_t>(std::size(shaders));
        pipelineDesc.vertexBindingCount = 0;
        pipelineDesc.vertexAttributeCount = 0;
        pipelineDesc.topology = RhiPrimitiveTopology::TriangleStrip;
        pipelineDesc.raster.cullMode = RhiCullMode::None;
        pipelineDesc.depthStencil.depthTestEnabled = true;
        pipelineDesc.depthStencil.depthWriteEnabled = false;
        pipelineDesc.depthStencil.depthCompare = RhiCompareOp::GreaterEqual; // reverse-Z
        pipelineDesc.depthStencil.stencilEnabled = false;
        pipelineDesc.blend.alphaBlendEnabled = true;                // over operator, back to front
        pipelineDesc.blend.alphaMode = RhiBlendAlphaMode::KeepDest;
        pipelineDesc.colorFormats = &colorFormat;
        pipelineDesc.colorFormatCount = 1;
        pipelineDesc.depthStencilFormat = RhiFormat::D32Float;

        m_pipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!m_pipeline.IsValid()) {
            DebugLog("GaussianSplatRenderPass: CreateRhiGraphicsPipeline failed.\n");
            return false;
        }
        m_pipelineLayoutBindable = device.GetBindablePipelineLayoutHandle(m_pipelineLayout);
        m_pipelineBindable = device.GetBindablePipelineHandle(m_pipeline);
        if (!m_pipelineLayoutBindable.IsValid() || !m_pipelineBindable.IsValid()) {
            DebugLog("GaussianSplatRenderPass: failed to resolve bindable pipeline handles.\n");
            return false;
        }
        return true;
    }
}
