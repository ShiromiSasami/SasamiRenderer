#define NOMINMAX
#include "Renderer/Passes/Fluid/UnderwaterRenderPass.h"

#include "Foundation/Math/MathUtil.h"
#include "Foundation/Tools/DebugOutput.h"
#include "Renderer/Passes/Fluid/OceanSurfaceRenderPass.h"
#include "Renderer/RenderGraph/RenderGraph.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Scene/LightSystem.h"
#include "Renderer/Scene/Skybox.h"

#include <iterator>
#include <string>
#include <vector>

namespace SasamiEngine::Render
{
    void UnderwaterRenderPass::BuildRequirements(RenderPassRequirementBuilder& builder) const
    {
        builder.RequireRhiGraphicsBase();
        builder.RequireCameraPV();
        builder.RequireFrameCoordinator();
        builder.RequireFrame();
    }

    void UnderwaterRenderPass::Setup(RenderGraphBuilder& builder) const
    {
        builder.Read("TransmissionSceneColor");
        builder.Read("SceneDepth");
        builder.Write("SceneColor");
        builder.UseColorTarget("SceneColor");
        builder.DependsOnPrevious();
    }

    // Camera CB layout (Underwater_PS):
    //   mvp    = inverse view-projection
    //   world  = params: row0 = absorption rgb, scattering; row1 = scatter colour rgb, max distance;
    //            row2 = camera depth below the surface, skybox bound, viewport width, height; row3 = 0
    //   extra0 = camera position; extra1 = sun direction (light to surface), intensity; extra2 = sun colour
    bool UnderwaterRenderPass::Execute(const RenderPassContextView& context) const
    {
        const RenderPassFrameInputs& inputs = context.Inputs();
        if (!m_initialized || !m_settings.enabled || !inputs.lighting.cameraUnderwater ||
            inputs.lighting.waterShading == nullptr) {
            return true;
        }
        if (!context.IsSatisfied() || inputs.camera.invPv == nullptr) {
            DebugLog("UnderwaterRenderPass::Execute: runtime context is invalid.\n");
            return false;
        }
        if (inputs.transmissionSceneColorSrv.ptr == 0 || inputs.gbuffer.depthSrv.ptr == 0) {
            return true;
        }
        auto* enc = inputs.execution.commandEncoder;
        enc->SetGraphicsPipelineLayout(m_pipelineLayoutBindable);
        enc->SetGraphicsPipeline(m_pipelineBindable);
        enc->SetViewports(reinterpret_cast<const RhiViewport*>(inputs.execution.viewport), 1);
        enc->SetScissors(reinterpret_cast<const RhiRect*>(inputs.execution.scissorRect), 1);
        enc->SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);

        const bool hasSkybox = inputs.skybox != nullptr && inputs.skybox->IsSkyboxTextureUploaded() &&
                               inputs.skybox->GetSkyboxSrv().ptr != 0;
        const OceanSurfaceShading& s = *inputs.lighting.waterShading;
        const float viewportWidth = inputs.execution.viewport ? static_cast<float>(inputs.execution.viewport->Width) : 1.0f;
        const float viewportHeight = inputs.execution.viewport ? static_cast<float>(inputs.execution.viewport->Height) : 1.0f;
        const float params[16] = {
            s.absorption[0], s.absorption[1], s.absorption[2], m_settings.scattering,
            s.scatterColor[0], s.scatterColor[1], s.scatterColor[2], m_settings.maxDistance,
            inputs.lighting.cameraWaterDepth, hasSkybox ? 1.0f : 0.0f, viewportWidth, viewportHeight,
            0.0f, 0.0f, 0.0f, 0.0f,
        };
        const float* cameraPos = inputs.camera.pos;
        const float extra0[4] = {
            cameraPos ? cameraPos[0] : 0.0f, cameraPos ? cameraPos[1] : 0.0f, cameraPos ? cameraPos[2] : 0.0f, 0.0f,
        };
        float sunDirection[3] = { 0.0f, -1.0f, 0.0f };
        float extra1[4] = { 0.0f, -1.0f, 0.0f, 1.0f };
        float extra2[4] = { 1.0f, 1.0f, 1.0f, 0.0f };
        if (inputs.lighting.lightSystem != nullptr) {
            const RenderDirectionalLight light = inputs.lighting.lightSystem->GetDirectionalLightSettings();
            Math::DirectionFromYawPitch(light.yaw, light.pitch, sunDirection);
            extra1[0] = sunDirection[0];
            extra1[1] = sunDirection[1];
            extra1[2] = sunDirection[2];
            extra1[3] = light.intensity;
            extra2[0] = light.color[0];
            extra2[1] = light.color[1];
            extra2[2] = light.color[2];
        }
        const RhiGpuAddress cb = inputs.execution.frameCoordinator->PushCameraCB(
            *inputs.execution.frame, inputs.camera.invPv, params, extra0, extra1, extra2);
        if (cb == 0) {
            DebugLog("UnderwaterRenderPass::Execute: PushCameraCB returned 0.\n");
            return false;
        }
        enc->SetGraphicsConstantBufferView(0, cb);
        enc->SetGraphicsDescriptorTable(1, { inputs.transmissionSceneColorSrv.ptr });
        enc->SetGraphicsDescriptorTable(2, { inputs.gbuffer.depthSrv.ptr });
        if (hasSkybox) {
            enc->SetGraphicsDescriptorTable(3, { inputs.skybox->GetSkyboxSrv().ptr });
        }
        enc->Draw({ 3u, 1u, 0u, 0u });
        return true;
    }

    bool UnderwaterRenderPass::Initialize(IRHIDevice& device)
    {
        if (m_initialized) {
            return true;
        }
        RhiBindingRangeDesc bindings[4]{};
        bindings[0].type = RhiBindingType::ConstantBuffer;
        bindings[0].visibility = RhiShaderStageFlags::All;
        bindings[0].baseRegister = 0; // b0 - camera CB
        bindings[0].inlineRootDescriptor = true;
        for (uint32_t i = 1; i < 4; ++i) {
            // t0 scene snapshot, t1 scene depth, t2 skybox cubemap (descriptor tables).
            bindings[i].type = RhiBindingType::ShaderResource;
            bindings[i].visibility = RhiShaderStageFlags::Pixel;
            bindings[i].baseRegister = i - 1;
            bindings[i].descriptorCount = 1;
        }
        RhiStaticSamplerDesc skySampler{};
        skySampler.visibility = RhiShaderStageFlags::Pixel;
        skySampler.shaderRegister = 0;
        skySampler.linearFilter = true;
        skySampler.clamp = true;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = static_cast<uint32_t>(std::size(bindings));
        layoutDesc.staticSamplers = &skySampler;
        layoutDesc.staticSamplerCount = 1u;
        m_pipelineLayout = device.CreateRhiPipelineLayout(layoutDesc);
        if (!m_pipelineLayout.IsValid()) {
            DebugLog("UnderwaterRenderPass: CreateRhiPipelineLayout failed.\n");
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        std::string vsTarget, psTarget;
        ShaderCompilationService::ResolveEffectiveVsPsTargets(device.GetDevice(), "6_6", vsTarget, psTarget);
        if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc("UnderwaterRenderPass", L"Fluid/Underwater_VS.hlsl", "VSMain", vsTarget.c_str(), vsBytecode) ||
            !ShaderCompilationService::GetOrCompileShaderBytecodeDxc("UnderwaterRenderPass", L"Fluid/Underwater_PS.hlsl", "PSMain", psTarget.c_str(), psBytecode)) {
            DebugLog("UnderwaterRenderPass: shader compilation failed.\n");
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
        pipelineDesc.topology = RhiPrimitiveTopology::TriangleList;
        pipelineDesc.raster.cullMode = RhiCullMode::None;
        pipelineDesc.depthStencil.depthTestEnabled = false;
        pipelineDesc.depthStencil.depthWriteEnabled = false;
        pipelineDesc.depthStencil.stencilEnabled = false;
        pipelineDesc.colorFormats = &colorFormat;
        pipelineDesc.colorFormatCount = 1;
        m_pipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!m_pipeline.IsValid()) {
            DebugLog("UnderwaterRenderPass: CreateRhiGraphicsPipeline failed.\n");
            return false;
        }
        m_pipelineLayoutBindable = device.GetBindablePipelineLayoutHandle(m_pipelineLayout);
        m_pipelineBindable = device.GetBindablePipelineHandle(m_pipeline);
        if (!m_pipelineLayoutBindable.IsValid() || !m_pipelineBindable.IsValid()) {
            DebugLog("UnderwaterRenderPass: failed to resolve bindable pipeline handles.\n");
            return false;
        }
        m_initialized = true;
        return true;
    }
}
