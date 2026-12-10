#include "Renderer/Passes/Sky/VoxelCloudRenderPass.h"

#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Resources/SrvDescriptorAllocator.h"
import Sasami.Common;

#include <iterator>
#include <vector>

namespace SasamiEngine::inline Renderer
{
    void VoxelCloudRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireCameraPV();
        builder.RequireCameraPos();
        builder.RequireFrameConstants();
    }

    void VoxelCloudRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        // The march stops at the scene depth it reads (the cloud's depth test).
        builder.Read("SceneDepth");
        builder.DependsOnPrevious();
    }

    bool VoxelCloudRenderPass::Execute(const RenderPassContextView& context) const
    {
        if (m_device == nullptr || !m_enabled || !m_volume.HasData()) return true;
        if (!context.IsSatisfied()) {
            DebugLog("VoxelCloudRenderPass::Execute: context is invalid.\n");
            return false;
        }
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (inputs.camera.invPv == nullptr || inputs.camera.pos == nullptr) return false;
        if (inputs.gbuffer.depthSrv.ptr == 0) return true;

        Clouds::VoxelCloudGpuConstants constants = Clouds::BuildVoxelCloudGpuConstants(
            m_settings, m_volume.Desc(), m_volume.NoFeatureDistance(), inputs.camera.pos);
        const float (&p)[11][4] = constants.params;
        const RhiGpuAddress cb = inputs.execution.frameConstants->PushCameraCB(
            inputs.camera.invPv, &p[0][0], p[4], p[5], p[6], p[7], p[8], p[9], p[10]);
        if (cb == 0) {
            DebugLog("VoxelCloudRenderPass::Execute: PushCameraCB returned 0.\n");
            return false;
        }

        auto* enc = inputs.execution.commandEncoder;
        enc->SetGraphicsPipelineLayout(m_pipelineLayoutBindable);
        enc->SetGraphicsPipeline(m_pipelineBindable);
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);
        enc->SetGraphicsConstantBufferView(0, cb);
        enc->SetGraphicsDescriptorTable(1, { m_tableGpu.ptr });
        enc->SetGraphicsDescriptorTable(2, { inputs.gbuffer.depthSrv.ptr });
        enc->Draw({ 3u, 1u, 0u, 0u });
        return true;
    }

    bool VoxelCloudRenderPass::Initialize(IRHIDevice& device, Resources::SrvDescriptorAllocator& allocator,
                                          std::string& outError)
    {
        if (m_device != nullptr) return true;
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12 || device.GetDevice() == nullptr) {
            outError = "VoxelCloudRenderPass: only the D3D12 backend is supported";
            return false;
        }

        RhiBindingRangeDesc bindings[3]{};
        bindings[0].type = RhiBindingType::ConstantBuffer;
        bindings[0].visibility = RhiShaderStageFlags::All;
        bindings[0].baseRegister = 0;  // b0 - VoxelCloudCB
        bindings[0].inlineRootDescriptor = true;
        bindings[1].type = RhiBindingType::ShaderResource;
        bindings[1].visibility = RhiShaderStageFlags::Pixel;
        bindings[1].baseRegister = 0;  // t0..t6 - SDF, density, type, noise R/G/B/A
        bindings[1].descriptorCount = Clouds::VoxelCloudGpuVolume::TEXTURE_COUNT;
        bindings[2].type = RhiBindingType::ShaderResource;
        bindings[2].visibility = RhiShaderStageFlags::Pixel;
        bindings[2].baseRegister = Clouds::VoxelCloudGpuVolume::TEXTURE_COUNT;  // t7 - scene depth
        bindings[2].descriptorCount = 1;

        RhiStaticSamplerDesc samplers[2]{};
        samplers[0].shaderRegister = 0;  // s0 - fields, clamp
        samplers[0].linearFilter = true;
        samplers[0].clamp = true;
        samplers[1].shaderRegister = 1;  // s1 - noise, wrap
        samplers[1].linearFilter = true;
        samplers[1].clamp = false;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = static_cast<uint32_t>(std::size(bindings));
        layoutDesc.staticSamplers = samplers;
        layoutDesc.staticSamplerCount = static_cast<uint32_t>(std::size(samplers));
        layoutDesc.allowInputAssembler = true;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!layout.IsValid()) {
            outError = "VoxelCloudRenderPass: CreateRhiPipelineLayout failed";
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        std::string vsTarget, psTarget;
        ShaderCompilationService::ResolveEffectiveVsPsTargets(device.GetDevice(), "6_6", vsTarget, psTarget);
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                "VoxelCloudRenderPass", L"Fluid/SmokeVolume_VS.hlsl", "VSMain", vsTarget.c_str(), vsBytecode)
            || !ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                "VoxelCloudRenderPass", L"Effects/Volumetric/Cloud/VoxelCloud_PS.hlsl", "PSMain", psTarget.c_str(),
                psBytecode)) {
            outError = "VoxelCloudRenderPass: shader compilation failed (SmokeVolume_VS / VoxelCloud_PS)";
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

        const RhiFormat colorFormat = RhiFormat::R16G16B16A16Float;  // SceneColor is HDR
        RhiGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.layout = layout;
        pipelineDesc.shaders = shaders;
        pipelineDesc.shaderCount = static_cast<uint32_t>(std::size(shaders));
        pipelineDesc.topology = RhiPrimitiveTopology::TriangleList;
        pipelineDesc.raster.cullMode = RhiCullMode::None;
        pipelineDesc.depthStencil.depthTestEnabled = false;
        pipelineDesc.depthStencil.depthWriteEnabled = false;
        pipelineDesc.depthStencil.stencilEnabled = false;
        // ONE / INV_SRC_ALPHA: the shader returns premultiplied (radiance, 1 - transmittance).
        pipelineDesc.blend.alphaBlendEnabled = true;
        pipelineDesc.blend.premultipliedAlpha = true;
        pipelineDesc.colorFormats = &colorFormat;
        pipelineDesc.colorFormatCount = 1;
        pipelineDesc.depthStencilFormat = RhiFormat::Unknown;
        const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!pipeline.IsValid()) {
            outError = "VoxelCloudRenderPass: CreateRhiGraphicsPipeline failed";
            return false;
        }
        m_pipelineLayoutBindable = device.GetBindablePipelineLayoutHandle(layout);
        m_pipelineBindable = device.GetBindablePipelineHandle(pipeline);
        if (!m_pipelineLayoutBindable.IsValid() || !m_pipelineBindable.IsValid()) {
            outError = "VoxelCloudRenderPass: failed to resolve bindable pipeline handles";
            return false;
        }

        // Slots of the main heap are never freed, so the table is taken once per pass object.
        if (!allocator.Allocate(Clouds::VoxelCloudGpuVolume::TEXTURE_COUNT, m_tableCpu, m_tableGpu)) {
            outError = "VoxelCloudRenderPass: SRV allocation failed";
            return false;
        }
        m_increment = device.GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        m_device = &device;
        return true;
    }

    void VoxelCloudRenderPass::Shutdown()
    {
        m_volume.Release();
        m_version = ~0ull;
    }

    bool VoxelCloudRenderPass::SetCloud(const Clouds::VoxelCloudFields& fields, const Clouds::VoxelCloudNoise& noise,
                                        uint64_t version, std::string& outError)
    {
        if (m_device == nullptr) {
            outError = "VoxelCloudRenderPass: not initialized";
            return false;
        }
        if (version == m_version && m_volume.HasData()) return true;
        m_version = ~0ull;
        // Upload waits for the GPU before it replaces the textures, so no frame in flight still reads the table.
        if (!m_volume.Upload(*m_device, fields, noise, outError)) return false;
        if (!m_volume.WriteViews({ m_tableCpu.ptr }, m_increment)) {
            m_volume.Release();
            outError = "VoxelCloudRenderPass: SRV creation failed";
            return false;
        }
        m_version = version;
        return true;
    }
}
