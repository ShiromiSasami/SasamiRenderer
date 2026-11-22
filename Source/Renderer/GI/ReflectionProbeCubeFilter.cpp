// ReflectionProbeCubeFilter.cpp
// RP-1: box downsample and GGX prefilter of a captured reflection probe cube, with the sky kernels
// (AtmosphereCubeDownsample_CS / AtmospherePrefilter_CS) on a root signature of AtmosphereSkyGenerator's layout.
#include "Renderer/GI/ReflectionProbeCubeFilter.h"

#include "Renderer/Resources/RenderPipelineStateCacheLog.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include "Foundation/Tools/DebugOutput.h"

#include "d3dx12.h"

#include <d3dcompiler.h>

#include <filesystem>
#include <system_error>

namespace SasamiEngine::Render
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
        const D3D12_DESCRIPTOR_RANGE lutRange{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 4, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
        const D3D12_DESCRIPTOR_RANGE outputRange{ D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
        const D3D12_DESCRIPTOR_RANGE mipRange{ D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 4, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };

        D3D12_ROOT_PARAMETER params[4] = {};
        params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.ShaderRegister = 0;
        params[0].Constants.RegisterSpace = 0;
        params[0].Constants.Num32BitValues = sizeof(AtmosphereConstants) / 4;
        params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        const D3D12_DESCRIPTOR_RANGE* ranges[3] = { &lutRange, &outputRange, &mipRange };
        for (int i = 0; i < 3; ++i) {
            params[i + 1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[i + 1].DescriptorTable.NumDescriptorRanges = 1;
            params[i + 1].DescriptorTable.pDescriptorRanges = ranges[i];
            params[i + 1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
        }

        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderRegister = 0;
        sampler.RegisterSpace = 0;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

        D3D12_ROOT_SIGNATURE_DESC rsDesc{};
        rsDesc.NumParameters = _countof(params);
        rsDesc.pParameters = params;
        rsDesc.NumStaticSamplers = 1;
        rsDesc.pStaticSamplers = &sampler;
        rsDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;

        Microsoft::WRL::ComPtr<ID3DBlob> sig;
        Microsoft::WRL::ComPtr<ID3DBlob> err;
        HRESULT hr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &err);
        if (FAILED(hr)) {
            if (err && err->GetBufferPointer()) {
                DebugLog(static_cast<const char*>(err->GetBufferPointer()));
                DebugLog("\n");
            }
            LogFail("ReflectionProbeCubeFilter: SerializeRootSignature", hr);
            return false;
        }
        hr = device.CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), m_rootSignature);
        if (FAILED(hr)) {
            LogFail("ReflectionProbeCubeFilter: CreateRootSignature", hr);
            return false;
        }
        return true;
    }

    bool ReflectionProbeCubeFilter::CreatePipeline(IRHIDevice& device, const std::string& computeProfile,
                                                   const wchar_t* path, PipelineState& out)
    {
        Microsoft::WRL::ComPtr<ID3DBlob> cs;
        if (!LoadShaderBlob(m_shaderBlobCache, path, "CSMain", computeProfile.c_str(), cs)) {
            return false;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = m_rootSignature.Get();
        pso.CS = { cs->GetBufferPointer(), cs->GetBufferSize() };
        const HRESULT hr = device.CreateComputePipelineState(pso, out);
        if (FAILED(hr)) {
            LogFail("ReflectionProbeCubeFilter: CreateComputePipelineState", hr);
            return false;
        }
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
