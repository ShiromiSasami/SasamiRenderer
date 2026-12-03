// RenderPipelineStateCacheEffects.cpp
// Fullscreen-triangle effect pipelines: Ray March, Volumetric Cloud.
// Each pipeline has its own layout (single CBV at b0, plus the cloud noise table) and is fully
// independent from the main PBR root signature.
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Resources/ShaderBlobCache.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include <d3dcompiler.h>
#include <filesystem>
#include <string>
#include <windows.h>

#include "Common/Tools/DebugOutput.h"

#pragma comment(lib, "d3dcompiler.lib")

namespace SasamiEngine::Renderer::Resources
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

    // Built through IRhiDevice (todo083 phase 1); the device owns the objects and the members hold
    // the encoder-bindable handles the passes bind as is. The descs match the hand-written D3D12 ones
    // they replace, except that RayMarch's layout no longer sets DENY_VERTEX_SHADER_ROOT_ACCESS (a
    // driver hint only; the VS reads no root parameter either way).
    bool RenderPipelineStateCache::InitializeEffectPipelines(GraphicsDevice& device,
                                                              const std::string& vertexProfile,
                                                              const std::string& pixelProfile)
    {
        auto createLayout = [&](const char* label, const RhiPipelineLayoutDesc& desc,
                                RhiPipelineLayoutHandle& outLayout, RhiPipelineLayoutHandle& outBindable) -> bool {
            outLayout = device.CreateRhiPipelineLayout(desc);
            outBindable = outLayout.IsValid() ? device.GetBindablePipelineLayoutHandle(outLayout) : RhiPipelineLayoutHandle{};
            if (!outBindable.IsValid()) {
                std::string msg = "RenderPipelineStateCache: ";
                msg += label;
                msg += " CreateRhiPipelineLayout failed\n";
                DebugLog(msg.c_str());
                return false;
            }
            return true;
        };
        auto createPso = [&](const char* label, RhiGraphicsPipelineDesc desc, const ComPtr<ID3DBlob>& vs,
                             const ComPtr<ID3DBlob>& ps, RhiPipelineHandle& outBindable) -> bool {
            RhiShaderModuleDesc shaders[2]{};
            shaders[0].bytecode = vs->GetBufferPointer();
            shaders[0].bytecodeSize = vs->GetBufferSize();
            shaders[0].entryPoint = "VSMain";
            shaders[0].stage = RhiShaderStageFlags::Vertex;
            shaders[1].bytecode = ps->GetBufferPointer();
            shaders[1].bytecodeSize = ps->GetBufferSize();
            shaders[1].entryPoint = "PSMain";
            shaders[1].stage = RhiShaderStageFlags::Pixel;
            desc.shaders = shaders;
            desc.shaderCount = 2;
            const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(desc);
            outBindable = pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
            if (!outBindable.IsValid()) {
                std::string msg = "RenderPipelineStateCache: ";
                msg += label;
                msg += " CreateRhiGraphicsPipeline failed\n";
                DebugLog(msg.c_str());
                return false;
            }
            return true;
        };

        const RhiFormat sceneColorFormat = RhiFormat::R16G16B16A16Float;

        // -------------------------------------------------------------------------
        // Ray March: single root CBV at b0 (pixel shader only)
        // -------------------------------------------------------------------------
        {
            RhiBindingRangeDesc cbv{};
            cbv.type = RhiBindingType::ConstantBuffer;
            cbv.visibility = RhiShaderStageFlags::Pixel;
            cbv.baseRegister = 0;
            cbv.inlineRootDescriptor = true;
            cbv.bufferResource = true;

            RhiPipelineLayoutDesc layoutDesc{};
            layoutDesc.bindings = &cbv;
            layoutDesc.bindingCount = 1;
            layoutDesc.allowInputAssembler = false;
            RhiPipelineLayoutHandle layout;
            if (!createLayout("RayMarch", layoutDesc, layout, m_rayMarchLayout)) return false;

            ComPtr<ID3DBlob> vs, ps;
            if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/RayMarch/RayMarch_VS.hlsl", "VSMain", vertexProfile.c_str(), vs)) return false;
            if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/RayMarch/RayMarch_PS.hlsl", "PSMain", pixelProfile.c_str(), ps)) return false;

            RhiGraphicsPipelineDesc desc{};
            desc.layout = layout;
            desc.raster.cullMode = RhiCullMode::None;
            desc.depthStencil.depthTestEnabled = false;
            desc.depthStencil.depthWriteEnabled = false;
            desc.colorFormats = &sceneColorFormat;
            desc.colorFormatCount = 1;
            if (!createPso("RayMarch", desc, vs, ps, m_rayMarchPipeline)) return false;
        }

        // -------------------------------------------------------------------------
        // Volumetric Cloud: root CBV at b0 (VS + PS visible), SRV table t0-t2 (cloud noise: shape 3D,
        // detail 3D, weather 2D; CloudNoiseTextures), trilinear wrap sampler s0.
        // -------------------------------------------------------------------------
        {
            RhiBindingRangeDesc bindings[2]{};
            bindings[0].type = RhiBindingType::ConstantBuffer;
            bindings[0].visibility = RhiShaderStageFlags::All;
            bindings[0].baseRegister = 0;
            bindings[0].inlineRootDescriptor = true;
            bindings[0].bufferResource = true;
            bindings[1].type = RhiBindingType::ShaderResource;
            bindings[1].visibility = RhiShaderStageFlags::Pixel;
            bindings[1].baseRegister = 0;
            bindings[1].descriptorCount = 3;

            // The noise is sampled with SampleLevel inside the march, so anisotropy buys nothing.
            RhiStaticSamplerDesc sampler{};
            sampler.visibility = RhiShaderStageFlags::Pixel;
            sampler.maxLod = RHI_SAMPLER_LOD_UNCLAMPED;

            RhiPipelineLayoutDesc layoutDesc{};
            layoutDesc.bindings = bindings;
            layoutDesc.bindingCount = 2;
            layoutDesc.staticSamplers = &sampler;
            layoutDesc.staticSamplerCount = 1;
            layoutDesc.allowInputAssembler = false;
            RhiPipelineLayoutHandle layout;
            if (!createLayout("VolumetricCloud", layoutDesc, layout, m_volumetricCloudLayout)) return false;

            ComPtr<ID3DBlob> vs, ps;
            if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/Volumetric/Cloud/VolumetricCloud_VS.hlsl", "VSMain", vertexProfile.c_str(), vs)) return false;
            if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/Volumetric/Cloud/VolumetricCloud_PS.hlsl", "PSMain", pixelProfile.c_str(), ps)) return false;

            // Colour SRC_ALPHA / INV_SRC_ALPHA, alpha ONE / INV_SRC_ALPHA; depth tested (reverse-Z
            // GREATER_EQUAL, the desc default) against D32 but not written.
            RhiGraphicsPipelineDesc desc{};
            desc.layout = layout;
            desc.raster.cullMode = RhiCullMode::None;
            desc.blend.alphaBlendEnabled = true;
            desc.blend.alphaMode = RhiBlendAlphaMode::Over;
            desc.depthStencil.depthTestEnabled = true;
            desc.depthStencil.depthWriteEnabled = false;
            desc.colorFormats = &sceneColorFormat;
            desc.colorFormatCount = 1;
            desc.depthStencilFormat = RhiFormat::D32Float;
            if (!createPso("VolumetricCloud", desc, vs, ps, m_volumetricCloudPipeline)) return false;
        }

        return true;
    }

} // namespace SasamiEngine::Renderer::Resources
