// RenderPipelineStateCacheSsao.cpp
// SSAO (Screen-Space Ambient Occlusion) + SSAO Blur pipeline creation.
// Both passes have their own root signatures and are independent from the PBR root signature.
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Resources/RenderPipelineStateCacheLog.h"
#include "NativeTools/Compile/Shader/ShaderBlobCache.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include <d3dcompiler.h>
#include <filesystem>
#include <string>
#include <windows.h>

import Sasami.Common;
#include "d3dx12.h"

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

    // Built through IRhiDevice (todo083 phase 1); the device owns the objects and the members only
    // borrow the bindable D3D12 pointers, like the SSR pipeline. The descs match the hand-written
    // D3D12 ones they replace: Flags NONE (no input assembler), point-clamp sampler with MaxLOD 0,
    // cull none, depth off.
    bool RenderPipelineStateCache::InitializeSsaoPipelines(GraphicsDevice& device,
                                                            const std::string& vertexProfile,
                                                            const std::string& pixelProfile)
    {
        RhiStaticSamplerDesc pointClampSampler{};
        pointClampSampler.visibility = RhiShaderStageFlags::Pixel;
        pointClampSampler.linearFilter = false;
        pointClampSampler.clamp = true;

        auto createLayout = [&](const char* label, const RhiBindingRangeDesc* bindings, uint32_t bindingCount,
                                RhiPipelineLayoutHandle& outLayout, ID3D12RootSignature*& outBorrowed) -> bool {
            RhiPipelineLayoutDesc desc{};
            desc.bindings = bindings;
            desc.bindingCount = bindingCount;
            desc.staticSamplers = &pointClampSampler;
            desc.staticSamplerCount = 1;
            desc.allowInputAssembler = false;
            outLayout = device.CreateRhiPipelineLayout(desc);
            const RhiPipelineLayoutHandle bindable =
                outLayout.IsValid() ? device.GetBindablePipelineLayoutHandle(outLayout) : RhiPipelineLayoutHandle{};
            if (!bindable.IsValid()) {
                std::string msg = "RenderPipelineStateCache: ";
                msg += label;
                msg += " CreateRhiPipelineLayout failed\n";
                DebugLog(msg.c_str());
                return false;
            }
            outBorrowed = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindable.id));
            return true;
        };

        auto createPso = [&](const char* label, RhiPipelineLayoutHandle layout, const ComPtr<ID3DBlob>& vs,
                             const ComPtr<ID3DBlob>& ps, RhiFormat colorFormat, ID3D12PipelineState*& outBorrowed) -> bool {
            RhiShaderModuleDesc shaders[2]{};
            shaders[0].bytecode = vs->GetBufferPointer();
            shaders[0].bytecodeSize = vs->GetBufferSize();
            shaders[0].entryPoint = "VSMain";
            shaders[0].stage = RhiShaderStageFlags::Vertex;
            shaders[1].bytecode = ps->GetBufferPointer();
            shaders[1].bytecodeSize = ps->GetBufferSize();
            shaders[1].entryPoint = "PSMain";
            shaders[1].stage = RhiShaderStageFlags::Pixel;

            RhiGraphicsPipelineDesc desc{};
            desc.layout = layout;
            desc.shaders = shaders;
            desc.shaderCount = 2;
            desc.raster.cullMode = RhiCullMode::None;
            desc.depthStencil.depthTestEnabled = false;
            desc.depthStencil.depthWriteEnabled = false;
            desc.colorFormats = &colorFormat;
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

        // -------------------------------------------------------------------------
        // SSAO layout
        // [0] t0 - depth SRV (PS only, descriptor table)
        // [1] t1 - normal SRV (PS only, descriptor table)
        // [2] t2 - GTAO depth mip atlas SRV (PS only, descriptor table)
        // [3] b0 - SSAO constant buffer (all stages, root CBV)
        // Static sampler: point-clamp at s0 (PS only)
        // The depth mip pass (SSAO_DepthMips_PS) shares this layout and reads only t0 and b0.
        // -------------------------------------------------------------------------
        RhiBindingRangeDesc ssaoBindings[4]{};
        for (uint32_t i = 0; i < 3; ++i) {
            ssaoBindings[i].type = RhiBindingType::ShaderResource;
            ssaoBindings[i].visibility = RhiShaderStageFlags::Pixel;
            ssaoBindings[i].baseRegister = i;
        }
        ssaoBindings[3].type = RhiBindingType::ConstantBuffer;
        ssaoBindings[3].visibility = RhiShaderStageFlags::All;
        ssaoBindings[3].inlineRootDescriptor = true;
        ssaoBindings[3].bufferResource = true;
        RhiPipelineLayoutHandle ssaoLayout;
        if (!createLayout("SSAO", ssaoBindings, 4, ssaoLayout, m_ssaoRootSignature)) return false;

        ComPtr<ID3DBlob> ssaoVS, ssaoPS, ssaoBlurPS, ssaoTemporalPS, ssaoDepthMipsPS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_VS.hlsl",      "VSMain", vertexProfile.c_str(), ssaoVS))      return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_PS.hlsl",      "PSMain", pixelProfile.c_str(),  ssaoPS))      return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_Blur_PS.hlsl", "PSMain", pixelProfile.c_str(),  ssaoBlurPS))  return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_Temporal_PS.hlsl", "PSMain", pixelProfile.c_str(), ssaoTemporalPS)) return false;

        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_DepthMips_PS.hlsl", "PSMain", pixelProfile.c_str(), ssaoDepthMipsPS)) return false;

        if (!createPso("SSAO", ssaoLayout, ssaoVS, ssaoPS, RhiFormat::R8G8B8A8UNorm, m_ssaoPipelineState)) return false;
        if (!createPso("SSAODepthMips", ssaoLayout, ssaoVS, ssaoDepthMipsPS, RhiFormat::R32Float,
                       m_ssaoDepthMipsPipelineState)) return false;

        // -------------------------------------------------------------------------
        // SSAO Blur layout
        // [0] t0 - raw SSAO SRV (PS only)
        // [1] t1 - depth SRV   (PS only)
        // [2] t2 - normal SRV  (PS only)
        // [3] b0 - SSAO CB     (PS only, root CBV)
        // Static sampler: point-clamp at s0 (PS only)
        // -------------------------------------------------------------------------
        RhiBindingRangeDesc blurBindings[4]{};
        for (uint32_t i = 0; i < 3; ++i) {
            blurBindings[i].type = RhiBindingType::ShaderResource;
            blurBindings[i].visibility = RhiShaderStageFlags::Pixel;
            blurBindings[i].baseRegister = i;
        }
        blurBindings[3].type = RhiBindingType::ConstantBuffer;
        blurBindings[3].visibility = RhiShaderStageFlags::Pixel;
        blurBindings[3].inlineRootDescriptor = true;
        blurBindings[3].bufferResource = true;
        RhiPipelineLayoutHandle blurLayout;
        if (!createLayout("SSAO Blur", blurBindings, 4, blurLayout, m_ssaoBlurRootSignature)) return false;

        if (!createPso("SSAOBlur", blurLayout, ssaoVS, ssaoBlurPS, RhiFormat::R8G8B8A8UNorm, m_ssaoBlurPipelineState)) return false;

        // SSAO temporal accumulation: same layout (t0 current AO, t1 depth, t2 history, b0),
        // RGBA16F history (r AO, g distance to camera; no two-channel RhiFormat yet); 8-bit AO would stall a 0.1 blend.
        if (!createPso("SSAOTemporal", blurLayout, ssaoVS, ssaoTemporalPS, RhiFormat::R16G16B16A16Float,
                       m_ssaoTemporalPipelineState)) return false;

        return true;
    }

} // namespace SasamiEngine::Renderer::Resources
