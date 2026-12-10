// RenderPipelineStateCacheContactShadow.cpp
// Screen-space contact shadow mask + depth/normal-aware (bilateral) blur pipelines. One root signature
// shared by the mask pass and both blur directions; independent from the deferred lighting root signature.
#include "Renderer/Resources/RenderPipelineStateCache.h"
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

    // Built through IRhiDevice (todo083 phase 1) like the SSAO pipelines; the device owns the objects
    // and the members borrow the bindable D3D12 pointers. The descs match the hand-written D3D12 ones
    // they replace: Flags NONE, anisotropic (8x) linear-wrap sampler over the whole mip chain, cull
    // none, depth off.
    bool RenderPipelineStateCache::InitializeContactShadowPipelines(GraphicsDevice& device,
                                                                     const std::string& vertexProfile,
                                                                     const std::string& pixelProfile)
    {
        // -------------------------------------------------------------------------
        // Contact shadow layout
        // [0] t0 - scene depth SRV            (PS only)
        // [1] t1 - GBuffer normal SRV (.w = camera distance)
        // [2] t2 - mask to blur (unused by the mask pass, still bound)
        // [3] b1 - LightCB                    (PS only, root CBV)
        // Static sampler: linear-wrap at s0, the sampler the contact march used in DeferredLighting.
        // -------------------------------------------------------------------------
        RhiBindingRangeDesc bindings[4]{};
        for (uint32_t i = 0; i < 3; ++i) {
            bindings[i].type = RhiBindingType::ShaderResource;
            bindings[i].visibility = RhiShaderStageFlags::Pixel;
            bindings[i].baseRegister = i;
        }
        bindings[3].type = RhiBindingType::ConstantBuffer;
        bindings[3].visibility = RhiShaderStageFlags::Pixel;
        bindings[3].baseRegister = 1;
        bindings[3].inlineRootDescriptor = true;
        bindings[3].bufferResource = true;

        RhiStaticSamplerDesc linearWrapSampler{};
        linearWrapSampler.visibility = RhiShaderStageFlags::Pixel;
        linearWrapSampler.maxAnisotropy = 8;
        linearWrapSampler.maxLod = RHI_SAMPLER_LOD_UNCLAMPED;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = 4;
        layoutDesc.staticSamplers = &linearWrapSampler;
        layoutDesc.staticSamplerCount = 1;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        const RhiPipelineLayoutHandle bindableLayout =
            layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
        if (!bindableLayout.IsValid()) {
            DebugLog("RenderPipelineStateCache: ContactShadow CreateRhiPipelineLayout failed\n");
            return false;
        }
        m_contactShadowRootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));

        auto createPso = [&](const char* label, const ComPtr<ID3DBlob>& vs, const ComPtr<ID3DBlob>& ps, const char* psEntry,
                             RhiFormat colorFormat, const RhiBlendStateDesc& blend,
                             ID3D12PipelineState*& outBorrowed) -> bool {
            RhiShaderModuleDesc shaders[2]{};
            shaders[0].bytecode = vs->GetBufferPointer();
            shaders[0].bytecodeSize = vs->GetBufferSize();
            shaders[0].entryPoint = "VSMain";
            shaders[0].stage = RhiShaderStageFlags::Vertex;
            shaders[1].bytecode = ps->GetBufferPointer();
            shaders[1].bytecodeSize = ps->GetBufferSize();
            shaders[1].entryPoint = psEntry;
            shaders[1].stage = RhiShaderStageFlags::Pixel;

            RhiGraphicsPipelineDesc desc{};
            desc.layout = layout;
            desc.shaders = shaders;
            desc.shaderCount = 2;
            desc.raster.cullMode = RhiCullMode::None;
            desc.depthStencil.depthTestEnabled = false;
            desc.depthStencil.depthWriteEnabled = false;
            desc.blend = blend;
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

        ComPtr<ID3DBlob> vs, maskPS, blurHPS, blurVPS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_VS.hlsl", "VSMain", vertexProfile.c_str(), vs)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Lighting/ContactShadow/ContactShadowMask_PS.hlsl", "PSMain", pixelProfile.c_str(), maskPS)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Lighting/ContactShadow/ContactShadowBlur_PS.hlsl", "PSBlurH", pixelProfile.c_str(), blurHPS)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Lighting/ContactShadow/ContactShadowBlur_PS.hlsl", "PSBlurV", pixelProfile.c_str(), blurVPS)) return false;

        const RhiBlendStateDesc opaque{};
        if (!createPso("ContactShadowMask", vs, maskPS, "PSMain", RhiFormat::R8UNorm, opaque, m_contactShadowMaskPipelineState)) return false;
        if (!createPso("ContactShadowBlurH", vs, blurHPS, "PSBlurH", RhiFormat::R8UNorm, opaque, m_contactShadowBlurHPipelineState)) return false;
        if (!createPso("ContactShadowBlurV", vs, blurVPS, "PSBlurV", RhiFormat::R8UNorm, opaque, m_contactShadowBlurVPipelineState)) return false;

        // Screen-space toon outline (ToonEdgeRenderPass) shares this layout (t2 = GBuffer specular
        // workflow there) and draws straight alpha onto SceneColor, leaving SceneColor's alpha as is.
        ComPtr<ID3DBlob> toonEdgePS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Toon/ToonEdge_PS.hlsl", "PSMain", pixelProfile.c_str(), toonEdgePS)) return false;
        RhiBlendStateDesc straightAlpha{};
        straightAlpha.alphaBlendEnabled = true;
        straightAlpha.alphaMode = RhiBlendAlphaMode::KeepDest;
        if (!createPso("ToonEdge", vs, toonEdgePS, "PSMain", RhiFormat::R16G16B16A16Float, straightAlpha, m_toonEdgePipelineState)) return false;
        return true;
    }

    // Screen-space subsurface scattering blur (SubsurfaceScatteringRenderPass). Kept in this file for the
    // shader loader; its own layout because the blur also reads the GBuffer specular workflow.
    bool RenderPipelineStateCache::InitializeSubsurfacePipelines(GraphicsDevice& device,
                                                                  const std::string& vertexProfile,
                                                                  const std::string& pixelProfile)
    {
        // -------------------------------------------------------------------------
        // Subsurface layout
        // [0] t0 - scene depth SRV
        // [1] t1 - GBuffer normal SRV (.w = camera distance)
        // [2] t2 - diffuse to blur ("SubsurfaceDiffuse" / "SubsurfaceBlurTemp")
        // [3] t3 - GBuffer specular workflow (a = shading selector, rgb = radius ratios)
        // [4] b1 - LightCB (root CBV)
        // No sampler: the blur loads texels.
        // -------------------------------------------------------------------------
        RhiBindingRangeDesc bindings[5]{};
        for (uint32_t i = 0; i < 4; ++i) {
            bindings[i].type = RhiBindingType::ShaderResource;
            bindings[i].visibility = RhiShaderStageFlags::Pixel;
            bindings[i].baseRegister = i;
        }
        bindings[4].type = RhiBindingType::ConstantBuffer;
        bindings[4].visibility = RhiShaderStageFlags::Pixel;
        bindings[4].baseRegister = 1;
        bindings[4].inlineRootDescriptor = true;
        bindings[4].bufferResource = true;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = 5;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        const RhiPipelineLayoutHandle bindableLayout =
            layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
        if (!bindableLayout.IsValid()) {
            DebugLog("RenderPipelineStateCache: Subsurface CreateRhiPipelineLayout failed\n");
            return false;
        }
        m_subsurfaceRootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));

        ComPtr<ID3DBlob> vs, blurHPS, blurVPS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_VS.hlsl", "VSMain", vertexProfile.c_str(), vs)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Lighting/Subsurface/SubsurfaceBlur_PS.hlsl", "PSBlurH", pixelProfile.c_str(), blurHPS)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Lighting/Subsurface/SubsurfaceBlur_PS.hlsl", "PSBlurV", pixelProfile.c_str(), blurVPS)) return false;

        auto createPso = [&](const char* label, const ComPtr<ID3DBlob>& ps, const char* psEntry,
                             const RhiBlendStateDesc& blend, ID3D12PipelineState*& outBorrowed) -> bool {
            RhiShaderModuleDesc shaders[2]{};
            shaders[0].bytecode = vs->GetBufferPointer();
            shaders[0].bytecodeSize = vs->GetBufferSize();
            shaders[0].entryPoint = "VSMain";
            shaders[0].stage = RhiShaderStageFlags::Vertex;
            shaders[1].bytecode = ps->GetBufferPointer();
            shaders[1].bytecodeSize = ps->GetBufferSize();
            shaders[1].entryPoint = psEntry;
            shaders[1].stage = RhiShaderStageFlags::Pixel;

            const RhiFormat colorFormat = RhiFormat::R16G16B16A16Float;
            RhiGraphicsPipelineDesc desc{};
            desc.layout = layout;
            desc.shaders = shaders;
            desc.shaderCount = 2;
            desc.raster.cullMode = RhiCullMode::None;
            desc.depthStencil.depthTestEnabled = false;
            desc.depthStencil.depthWriteEnabled = false;
            desc.blend = blend;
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

        // The vertical pass adds the blurred diffuse onto SceneColor and leaves its alpha as is.
        const RhiBlendStateDesc opaque{};
        RhiBlendStateDesc addToSceneColor{};
        addToSceneColor.alphaBlendEnabled = true;
        addToSceneColor.additive = true;
        addToSceneColor.alphaMode = RhiBlendAlphaMode::KeepDest;
        if (!createPso("SubsurfaceBlurH", blurHPS, "PSBlurH", opaque, m_subsurfaceBlurHPipelineState)) return false;
        if (!createPso("SubsurfaceBlurV", blurVPS, "PSBlurV", addToSceneColor, m_subsurfaceBlurVPipelineState)) return false;
        return true;
    }

} // namespace SasamiEngine::Renderer::Resources
