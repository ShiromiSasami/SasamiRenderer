// ReflectionProbeCubeFilter.cpp
// RP-1: box downsample and GGX prefilter of a captured reflection probe cube, with the sky kernels
// (AtmosphereCubeDownsample_CS / AtmospherePrefilter_CS) on a root signature of AtmosphereSkyGenerator's layout.
#include "Renderer/GI/ReflectionProbeCubeFilter.h"

#include "Renderer/Resources/ShaderCompilationService.h"

import Sasami.Common;

#include "d3dx12.h"

#include <d3dcompiler.h>

#include <filesystem>
#include <system_error>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        // Same file-local shader loader as AtmosphereSkyGenerator.cpp (each PSO-building translation unit keeps
        // its own copy rather than sharing one across .cpp files).
        bool LoadShaderBlob(ShaderBlobCache& cache,
                            const wchar_t* relativePath,
                            const char* entry,
                            const char* target,
                            Microsoft::WRL::ComPtr<ID3DBlob>& outBlob)
        {
            const std::filesystem::path sourcePath = ShaderCompilationService::ResolveShaderPath(relativePath);
            const std::filesystem::path compiledPath =
                ShaderCompilationService::ResolveCompiledShaderPath(sourcePath, entry, target);
            outBlob.Reset();

            outBlob = cache.GetOrResolve(compiledPath.wstring(), [&]() -> Microsoft::WRL::ComPtr<ID3DBlob>
            {
                Microsoft::WRL::ComPtr<ID3DBlob> blob;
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
                    return Microsoft::WRL::ComPtr<ID3DBlob>();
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

        // Root constants b0; layout of AtmosphereConstants in Shaders/Compute/Sky/AtmosphereCommon.hlsli.
        // The two kernels read only size and filter.
        struct AtmosphereConstants
        {
            float sun[4];
            float sunIllum[4];
            float moon[4];
            float moonIllum[4];
            float stars[4];
            float starAxis[4];
            uint32_t size[4];
            float filter[4];
        };
        static_assert(sizeof(AtmosphereConstants) == 128, "AtmosphereConstants must be 32 root constants");

        UINT Groups(UINT size)
        {
            return (size + 7u) / 8u;
        }
    }

    bool ReflectionProbeCubeFilter::Initialize(IRHIDevice& device)
    {
        m_ready = false;
        const std::string configuredShaderModel = ShaderCompilationService::GetConfiguredShaderModel();
        const std::string shaderModel = ShaderCompilationService::ResolveEffectiveShaderModel(device.GetDevice(), configuredShaderModel);
        const std::string computeProfile = "cs_" + shaderModel;
        if (!CreateRootSignature(device) ||
            !CreatePipeline(device, computeProfile, L"Compute/Sky/AtmosphereCubeDownsample_CS.hlsl", m_downsample) ||
            !CreatePipeline(device, computeProfile, L"Compute/Sky/AtmospherePrefilter_CS.hlsl", m_prefilter)) {
            DebugLog("ReflectionProbeCubeFilter::Initialize: pipeline creation failed.\n");
            return false;
        }
        m_ready = true;
        return true;
    }

    bool ReflectionProbeCubeFilter::CreateRootSignature(IRHIDevice& device)
    {
        // The device keeps what it creates, so a retry after a partial failure reuses what already exists.
        if (m_rootSignature) {
            return true;
        }
        // [0] 32 constants b0, [1] SRV t0-t3, [2] UAV u0, [3] SRV t4, s0 linear clamp over all mips.
        // CreateRhiPipelineLayout makes one root parameter per binding, in this order.
        RhiBindingRangeDesc bindings[4]{};
        bindings[0].type = RhiBindingType::RootConstants;
        bindings[0].rootConstantCount = sizeof(AtmosphereConstants) / 4;
        bindings[1].type = RhiBindingType::ShaderResource;
        bindings[1].descriptorCount = 4;
        bindings[2].type = RhiBindingType::UnorderedAccess;
        bindings[3].type = RhiBindingType::ShaderResource;
        bindings[3].baseRegister = 4;
        RhiStaticSamplerDesc sampler{};
        sampler.visibility = RhiShaderStageFlags::All;
        sampler.clamp = true;
        sampler.maxLod = RHI_SAMPLER_LOD_UNCLAMPED;
        RhiPipelineLayoutDesc layoutDesc{};
        layoutDesc.bindings = bindings;
        layoutDesc.bindingCount = 4;
        layoutDesc.staticSamplers = &sampler;
        layoutDesc.staticSamplerCount = 1;
        layoutDesc.allowInputAssembler = false;
        m_layout = device.CreateRhiPipelineLayout(layoutDesc);
        const RhiPipelineLayoutHandle bindableLayout =
            m_layout.IsValid() ? device.GetBindablePipelineLayoutHandle(m_layout) : RhiPipelineLayoutHandle{};
        if (!bindableLayout.IsValid()) {
            DebugLog("ReflectionProbeCubeFilter: CreateRhiPipelineLayout failed.\n");
            return false;
        }
        m_rootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));
        return true;
    }

    bool ReflectionProbeCubeFilter::CreatePipeline(IRHIDevice& device, const std::string& computeProfile,
                                                   const wchar_t* path, ID3D12PipelineState*& out)
    {
        if (out) {
            return true;
        }
        Microsoft::WRL::ComPtr<ID3DBlob> cs;
        if (!LoadShaderBlob(m_shaderBlobCache, path, "CSMain", computeProfile.c_str(), cs)) {
            return false;
        }
        RhiComputePipelineDesc desc{};
        desc.layout = m_layout;
        desc.shader.bytecode = cs->GetBufferPointer();
        desc.shader.bytecodeSize = cs->GetBufferSize();
        desc.shader.entryPoint = "CSMain";
        desc.shader.stage = RhiShaderStageFlags::Compute;
        const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
        const RhiPipelineHandle bindable =
            pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
        if (!bindable.IsValid()) {
            DebugLog("ReflectionProbeCubeFilter: CreateRhiComputePipeline failed.\n");
            return false;
        }
        out = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
        return true;
    }

    void ReflectionProbeCubeFilter::Downsample(CommandList* cmdList, GpuDescriptorHandle srcMipSrvTable,
                                               GpuDescriptorHandle dstMipUav, UINT dstSize, UINT srcSize)
    {
        AtmosphereConstants constants{};
        constants.size[0] = dstSize;
        constants.size[1] = dstSize;
        constants.size[2] = srcSize;
        cmdList->SetComputeRootSignature(m_rootSignature);
        cmdList->SetPipelineState(m_downsample);
        cmdList->SetComputeRoot32BitConstants(0, sizeof(AtmosphereConstants) / 4, &constants, 0);
        cmdList->SetComputeRootDescriptorTable(2, dstMipUav);
        cmdList->SetComputeRootDescriptorTable(3, srcMipSrvTable);
        cmdList->Dispatch(Groups(dstSize), Groups(dstSize), 6);
    }

    void ReflectionProbeCubeFilter::Prefilter(CommandList* cmdList, GpuDescriptorHandle sourceCubeTable,
                                              GpuDescriptorHandle dstMipUav, UINT dstSize, float roughness,
                                              UINT sampleCount, UINT sourceMipCount, UINT sourceFaceSize)
    {
        AtmosphereConstants constants{};
        constants.size[0] = dstSize;
        constants.size[1] = dstSize;
        constants.filter[0] = roughness;
        constants.filter[1] = static_cast<float>(sourceMipCount);
        constants.filter[2] = static_cast<float>(sourceFaceSize);
        constants.filter[3] = static_cast<float>(sampleCount);
        cmdList->SetComputeRootSignature(m_rootSignature);
        cmdList->SetPipelineState(m_prefilter);
        cmdList->SetComputeRoot32BitConstants(0, sizeof(AtmosphereConstants) / 4, &constants, 0);
        cmdList->SetComputeRootDescriptorTable(1, sourceCubeTable);
        cmdList->SetComputeRootDescriptorTable(2, dstMipUav);
        cmdList->Dispatch(Groups(dstSize), Groups(dstSize), 6);
    }
}
