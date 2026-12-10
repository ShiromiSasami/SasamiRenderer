// RenderPipelineStateCacheVolumetricFog.cpp
// Ray-marched height fog (VF-1a): one root signature + one PSO, independent from the deferred lighting one.
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "NativeTools/Compile/Shader/ShaderBlobCache.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include <d3dcompiler.h>
#include <filesystem>
#include <string>
#include <windows.h>

import Sasami.Common;

#pragma comment(lib, "d3dcompiler.lib")

namespace SasamiEngine::inline Renderer::Resources
{
    using Microsoft::WRL::ComPtr;

    namespace
    {
        static bool LoadShaderBlob(ShaderBlobCache& cache, const wchar_t* relPath, const char* entry, const char* profile,
                                   ComPtr<ID3DBlob>& outBlob)
        {
            const auto srcPath      = ShaderCompilationService::ResolveShaderPath(relPath);
            const auto compiledPath = ShaderCompilationService::ResolveCompiledShaderPath(srcPath, entry, profile);
            outBlob.Reset();

            outBlob = cache.GetOrResolve(compiledPath.wstring(), [&]() -> ComPtr<ID3DBlob>
            {
                ComPtr<ID3DBlob> blob;
                if (ShaderCompilationService::IsCompiledShaderUpToDate(compiledPath, srcPath)) {
                    if (SUCCEEDED(D3DReadFileToBlob(compiledPath.c_str(), blob.GetAddressOf()))) {
                        ShaderCompilationService::LogShaderResolveMessage(srcPath, entry, profile,
                            "loaded precompiled shader", compiledPath);
                        return blob;
                    }
                    ShaderCompilationService::LogShaderResolveMessage(srcPath, entry, profile,
                        "failed to read precompiled shader, falling back to runtime compile", compiledPath);
                } else {
                    ShaderCompilationService::LogShaderResolveMessage(srcPath, entry, profile,
                        "precompiled shader missing or stale, runtime compiling", compiledPath);
                }

                if (!ShaderCompilationService::CompileShader(srcPath, entry, profile, blob)) {
                    std::string msg = "RenderPipelineStateCache: shader compile failed: ";
                    msg += srcPath.string();
                    DebugLogDialog(msg.c_str(), L"Shader Initialize Error", MB_OK | MB_ICONERROR);
                    return ComPtr<ID3DBlob>();
                }

                std::error_code ec;
                std::filesystem::create_directories(compiledPath.parent_path(), ec);
                if (!ec)
                    D3DWriteBlobToFile(blob.Get(), compiledPath.c_str(), TRUE);

                ShaderCompilationService::LogShaderResolveMessage(srcPath, entry, profile,
                    "runtime compiled shader and updated cache", compiledPath);
                return blob;
            });

            return outBlob.Get() != nullptr;
        }

    } // anonymous namespace

    // Built through IRhiDevice (todo083 phase 1) like the contact shadow pipelines; the device owns the
    // objects and the members borrow the bindable D3D12 pointers. The descs match the hand-written
    // D3D12 ones they replace (Flags NONE, cull none, depth off, SceneColor target).
    bool RenderPipelineStateCache::InitializeVolumetricFogPipeline(GraphicsDevice& device,
                                                                    const std::string& vertexProfile,
                                                                    const std::string& pixelProfile)
    {
        // The binding index is the root parameter index the passes bind by:
        // [0] b0 - fog constants (44 root constants, PS; VF-1c added the previous VP + temporal block)
        // [1] t0 - scene depth SRV
        // [2] t1 - directional shadow map array (CSM)
        // [3] b1 - LightCB (root CBV)
        // [4] t2 - froxel volume SRV (apply pass, froxel mode; FroxelFogVolume)
        // [5] u1 - froxel volume UAV (inject pass)
        // [6] t3 - VF-1c medium history read (inject pass, previous frame)
        // [7] u2 - VF-1c medium history write (inject pass)
        // [8] t4 / [9] t5 - VF-2 point / spot light buffers (root SRVs)
        // [10] b2 - FG-1 WaterFogShadeCB, [11] t6 sheet state, [12] t7 water heights (root descriptors,
        //           bound only while the sheet is on; the shader reads them only when g_fogExtra.z = 1)
        // [13] t8 - VF-2b local shadow atlas (spot / point shadow maps), read only when g_fogExtra.w = 1
        // [14] t9 - FG-2 wind haze field (WindHazeField state buffer), read only when g_fogExtra.z has bit 2.
        //           A table: a root SRV would take 2 DWORDs and the layout already uses 63 of the 64.
        // Static samplers: s1 the shadow comparison sampler, s0 trilinear clamp for the froxel volume.
        RhiBindingRangeDesc bindings[15]{};
        for (RhiBindingRangeDesc& binding : bindings) {
            binding.visibility = RhiShaderStageFlags::Pixel;
        }
        bindings[0].type = RhiBindingType::RootConstants;
        bindings[0].baseRegister = 0;
        bindings[0].rootConstantCount = 44;
        auto setTable = [&](uint32_t index, RhiBindingType type, uint32_t reg) {
            bindings[index].type = type;
            bindings[index].baseRegister = reg;
        };
        setTable(1, RhiBindingType::ShaderResource, 0);
        setTable(2, RhiBindingType::ShaderResource, 1);
        setTable(4, RhiBindingType::ShaderResource, 2);
        setTable(5, RhiBindingType::UnorderedAccess, 1);
        setTable(6, RhiBindingType::ShaderResource, 3);
        setTable(7, RhiBindingType::UnorderedAccess, 2);
        setTable(13, RhiBindingType::ShaderResource, 8);
        setTable(14, RhiBindingType::ShaderResource, 9);
        auto setRoot = [&](uint32_t index, RhiBindingType type, uint32_t reg) {
            bindings[index].type = type;
            bindings[index].baseRegister = reg;
            bindings[index].inlineRootDescriptor = true;
            bindings[index].bufferResource = true;
        };
        setRoot(3, RhiBindingType::ConstantBuffer, 1);
        setRoot(8, RhiBindingType::ShaderResource, 4);
        setRoot(9, RhiBindingType::ShaderResource, 5);
        setRoot(10, RhiBindingType::ConstantBuffer, 2);
        setRoot(11, RhiBindingType::ShaderResource, 6);
        setRoot(12, RhiBindingType::ShaderResource, 7);

        RhiStaticSamplerDesc samplers[2]{};
        samplers[0].shaderRegister = 1;
        samplers[0].comparison = true;
        samplers[0].compareOp = RhiCompareOp::GreaterEqual;
        samplers[0].clamp = true;
        samplers[0].maxLod = RHI_SAMPLER_LOD_UNCLAMPED;
        samplers[1].shaderRegister = 0;
        samplers[1].clamp = true;
        samplers[1].maxLod = RHI_SAMPLER_LOD_UNCLAMPED;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = 15;
        layoutDesc.staticSamplers = samplers;
        layoutDesc.staticSamplerCount = 2;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        const RhiPipelineLayoutHandle bindableLayout =
            layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
        if (!bindableLayout.IsValid()) {
            DebugLog("RenderPipelineStateCache: VolumetricFog CreateRhiPipelineLayout failed\n");
            return false;
        }
        m_volumetricFogRootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));

        ComPtr<ID3DBlob> vs;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_VS.hlsl", "VSMain", vertexProfile.c_str(), vs)) return false;

        auto createPso = [&](const char* label, const wchar_t* psPath, const RhiBlendStateDesc& blend,
                             ID3D12PipelineState*& outBorrowed) -> bool {
            ComPtr<ID3DBlob> ps;
            if (!LoadShaderBlob(m_shaderBlobCache, psPath, "PSMain", pixelProfile.c_str(), ps)) return false;

            RhiShaderModuleDesc shaders[2]{};
            shaders[0].bytecode = vs->GetBufferPointer();
            shaders[0].bytecodeSize = vs->GetBufferSize();
            shaders[0].entryPoint = "VSMain";
            shaders[0].stage = RhiShaderStageFlags::Vertex;
            shaders[1].bytecode = ps->GetBufferPointer();
            shaders[1].bytecodeSize = ps->GetBufferSize();
            shaders[1].entryPoint = "PSMain";
            shaders[1].stage = RhiShaderStageFlags::Pixel;

            const RhiFormat sceneColorFormat = RhiFormat::R16G16B16A16Float;
            RhiGraphicsPipelineDesc desc{};
            desc.layout = layout;
            desc.shaders = shaders;
            desc.shaderCount = 2;
            desc.raster.cullMode = RhiCullMode::None;
            desc.depthStencil.depthTestEnabled = false;
            desc.depthStencil.depthWriteEnabled = false;
            desc.blend = blend;
            desc.colorFormats = &sceneColorFormat;
            desc.colorFormatCount = 1;
            const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(desc);
            const RhiPipelineHandle bindable =
                pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
            if (!bindable.IsValid()) {
                std::string msg = "RenderPipelineStateCache: ";
                msg += label;
                msg += " CreateRhiGraphicsPipeline failed\n";
                DebugLog(msg.c_str());
                return false;
            }
            outBorrowed = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
            return true;
        };

        // final = scene * T + S: the PS writes (S, T), so colour = src * ONE + dst * SRC_ALPHA and the
        // target's alpha is kept.
        RhiBlendStateDesc fogBlend{};
        fogBlend.alphaBlendEnabled = true;
        fogBlend.transmittance = true;
        fogBlend.alphaMode = RhiBlendAlphaMode::KeepDest;
        if (!createPso("VolumetricFog", L"Effects/Volumetric/Fog/VolumetricFog_PS.hlsl", fogBlend,
                       m_volumetricFogPipelineState)) return false;

        // Inject: same layout and target format, colour writes off (it only writes the UAV).
        RhiBlendStateDesc noColorWrite{};
        noColorWrite.colorWriteEnabled = false;
        if (!createPso("VolumetricFogInject", L"Effects/Volumetric/Fog/VolumetricFogInject_PS.hlsl", noColorWrite,
                       m_volumetricFogInjectPipelineState)) return false;

        // AP-1 aerial perspective: same layout (b0 constants, t0 depth, t2 volume, s0 trilinear clamp)
        // and the same scene * T + S blend.
        if (!createPso("AerialPerspective", L"Effects/Sky/AerialPerspective/AerialPerspective_PS.hlsl", fogBlend,
                       m_aerialPerspectivePipelineState)) return false;
        return true;
    }
}
