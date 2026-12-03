#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Resources/RenderPipelineStateCacheLog.h"
#include "Renderer/Resources/ShaderBlobCache.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include "Common/Tools/DebugOutput.h"

#include <d3dcompiler.h>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>
#include <wrl/client.h>

namespace SasamiEngine::Renderer::Resources
{
    namespace
    {
        using Microsoft::WRL::ComPtr;

        bool LoadShaderBlob(ShaderBlobCache& cache,
                            const wchar_t* relativePath,
                            const char* entry,
                            const char* target,
                            ComPtr<ID3DBlob>& outBlob)
        {
            const std::filesystem::path sourcePath = ShaderCompilationService::ResolveShaderPath(relativePath);
            const std::filesystem::path compiledPath =
                ShaderCompilationService::ResolveCompiledShaderPath(sourcePath, entry, target);
            outBlob.Reset();

            outBlob = cache.GetOrResolve(compiledPath.wstring(), [&]() -> ComPtr<ID3DBlob>
            {
                ComPtr<ID3DBlob> blob;
                if (ShaderCompilationService::IsCompiledShaderUpToDate(compiledPath, sourcePath) &&
                    SUCCEEDED(D3DReadFileToBlob(compiledPath.c_str(), blob.GetAddressOf()))) {
                    ShaderCompilationService::LogShaderResolveMessage(sourcePath, entry, target,
                                                                      "loaded precompiled shader", compiledPath);
                    return blob;
                }

                ShaderCompilationService::LogShaderResolveMessage(sourcePath, entry, target,
                                                                  "precompiled shader missing or stale, runtime compiling",
                                                                  compiledPath);
                if (!ShaderCompilationService::CompileShader(sourcePath, entry, target, blob)) {
                    return ComPtr<ID3DBlob>();
                }

                std::error_code ec;
                std::filesystem::create_directories(compiledPath.parent_path(), ec);
                if (ec) {
                    ShaderCompilationService::LogShaderResolveMessage(sourcePath, entry, target,
                                                                      "cache directory creation failed; keeping runtime blob only",
                                                                      compiledPath);
                    return blob;
                }

                const HRESULT writeHr = D3DWriteBlobToFile(blob.Get(), compiledPath.c_str(), TRUE);
                if (FAILED(writeHr)) {
                    ShaderCompilationService::LogShaderResolveMessage(sourcePath, entry, target,
                                                                      "compiled shader could not be written",
                                                                      compiledPath);
                } else {
                    ShaderCompilationService::LogShaderResolveMessage(sourcePath, entry, target,
                                                                      "runtime compiled shader and updated cache",
                                                                      compiledPath);
                }
                return blob;
            });

            return outBlob.Get() != nullptr;
        }
    }

    bool RenderPipelineStateCache::InitializeScreenSpaceReflectionPipeline(GraphicsDevice& device,
                                                                          const std::string& computeProfile)
    {
        // Root parameters in binding order (the RHI layout keeps it): 0-3 SRV tables t0-t3 (depth, normal,
        // material, scene colour), 4 UAV table u0, 5 root CBV b0, 6 SRV table t4-t6. Compute visibility maps to
        // D3D12_SHADER_VISIBILITY_ALL, as before.
        RhiBindingRangeDesc bindings[7]{};
        for (uint32_t i = 0; i < 4; ++i) {
            bindings[i].type = RhiBindingType::ShaderResource;
            bindings[i].visibility = RhiShaderStageFlags::Compute;
            bindings[i].baseRegister = i;
        }
        bindings[4].type = RhiBindingType::UnorderedAccess;
        bindings[4].visibility = RhiShaderStageFlags::Compute;
        bindings[5].type = RhiBindingType::ConstantBuffer;
        bindings[5].visibility = RhiShaderStageFlags::Compute;
        bindings[5].inlineRootDescriptor = true;
        bindings[5].bufferResource = true;
        // Matches IblSystem::PublishIblSrvs layout: [0]=irradiance, [1]=prefilter, [2]=BRDF LUT.
        bindings[6].type = RhiBindingType::ShaderResource;
        bindings[6].visibility = RhiShaderStageFlags::Compute;
        bindings[6].baseRegister = 4;
        bindings[6].descriptorCount = 3;

        RhiStaticSamplerDesc sampler{};
        sampler.visibility = RhiShaderStageFlags::Compute;
        sampler.linearFilter = true;
        sampler.clamp = true;

        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = static_cast<uint32_t>(std::size(bindings));
        layoutDesc.staticSamplers = &sampler;
        layoutDesc.staticSamplerCount = 1;
        layoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
        const RhiPipelineLayoutHandle bindableLayout =
            layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
        if (!bindableLayout.IsValid()) {
            DebugLog("RenderPipelineStateCache: SSR CreateRhiPipelineLayout failed\n");
            return false;
        }
        // The device owns the root signature; the member only borrows it.
        m_screenSpaceReflectionRootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));

        ComPtr<ID3DBlob> ssrCS;
        if (!LoadShaderBlob(m_shaderBlobCache,
                            L"Effects/Reflections/SSR/ScreenSpaceReflection_CS.hlsl",
                            "CSMain",
                            computeProfile.c_str(),
                            ssrCS)) {
            return false;
        }

        RhiComputePipelineDesc pipelineDesc{};
        pipelineDesc.layout = layout;
        pipelineDesc.shader.bytecode = ssrCS->GetBufferPointer();
        pipelineDesc.shader.bytecodeSize = ssrCS->GetBufferSize();
        pipelineDesc.shader.entryPoint = "CSMain";
        pipelineDesc.shader.stage = RhiShaderStageFlags::Compute;
        const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);
        const RhiPipelineHandle bindablePipeline =
            pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
        if (!bindablePipeline.IsValid()) {
            DebugLog("RenderPipelineStateCache: SSR CreateRhiComputePipeline failed\n");
            return false;
        }
        m_screenSpaceReflectionPipelineState = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindablePipeline.id));
        return true;
    }
}
