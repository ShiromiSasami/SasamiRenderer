// RenderPipelineStateCacheVolumetricFog.cpp
// Ray-marched height fog (VF-1a): one root signature + one PSO, independent from the deferred lighting one.
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Resources/RenderPipelineStateCacheLog.h"
#include "Renderer/Resources/ShaderBlobCache.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include <d3dcompiler.h>
#include <filesystem>
#include <string>
#include <windows.h>

#include "Foundation/Tools/DebugOutput.h"
#include "d3dx12.h"

#pragma comment(lib, "d3dcompiler.lib")

namespace SasamiEngine::Render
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

    bool RenderPipelineStateCache::InitializeVolumetricFogPipeline(GraphicsDevice& device,
                                                                    const std::string& vertexProfile,
                                                                    const std::string& pixelProfile)
    {
        // [0] b0 - fog constants (20 root constants, PS)
        // [1] t0 - scene depth SRV
        // [2] t1 - directional shadow map array (CSM)
        // [3] b1 - LightCB (root CBV)
        // [4] t2 - froxel volume SRV (apply pass, froxel mode; FroxelFogVolume)
        // [5] u1 - froxel volume UAV (inject pass)
        // Static samplers: s1 the shadow comparison sampler, s0 trilinear clamp for the froxel volume.
        D3D12_DESCRIPTOR_RANGE ranges[4] = {};
        D3D12_ROOT_PARAMETER params[6] = {};
        params[0].ParameterType            = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
        params[0].Constants.ShaderRegister = 0;
        params[0].Constants.RegisterSpace  = 0;
        params[0].Constants.Num32BitValues = 20;
        params[0].ShaderVisibility         = D3D12_SHADER_VISIBILITY_PIXEL;
        ranges[0] = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
        ranges[1] = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 1, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
        ranges[2] = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 2, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
        ranges[3] = { D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 1, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
        const UINT tableParams[4] = { 1, 2, 4, 5 };
        for (UINT i = 0; i < 4; ++i) {
            D3D12_ROOT_PARAMETER& param = params[tableParams[i]];
            param.ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            param.DescriptorTable.NumDescriptorRanges = 1;
            param.DescriptorTable.pDescriptorRanges   = &ranges[i];
            param.ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;
        }
        params[3].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[3].Descriptor.ShaderRegister = 1;
        params[3].Descriptor.RegisterSpace  = 0;
        params[3].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC samplers[2] = { MakeShadowComparisonSampler(1), MakeLinearWrapSampler(0) };
        samplers[1].Filter        = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        samplers[1].MaxAnisotropy = 1;
        samplers[1].AddressU      = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[1].AddressV      = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        samplers[1].AddressW      = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;

        D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
        rsDesc.NumParameters     = 6;
        rsDesc.pParameters       = params;
        rsDesc.NumStaticSamplers = 2;
        rsDesc.pStaticSamplers   = samplers;
        rsDesc.Flags             = D3D12_ROOT_SIGNATURE_FLAG_NONE;

        ComPtr<ID3DBlob> sig, sigErr;
        HRESULT hr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &sigErr);
        if (FAILED(hr)) {
            if (sigErr && sigErr->GetBufferPointer() && sigErr->GetBufferSize() > 0) {
                DebugLog(static_cast<const char*>(sigErr->GetBufferPointer()));
                DebugLog("\n");
            }
            LogFail("RenderPipelineStateCache: VolumetricFog SerializeRootSignature", hr);
            return false;
        }
        hr = device.CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), m_volumetricFogRootSignature);
        if (FAILED(hr)) { LogFail("RenderPipelineStateCache: VolumetricFog CreateRootSignature", hr); return false; }

        ComPtr<ID3DBlob> vs, ps, injectPS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_VS.hlsl", "VSMain", vertexProfile.c_str(), vs)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/Volumetric/Fog/VolumetricFog_PS.hlsl", "PSMain", pixelProfile.c_str(), ps)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/Volumetric/Fog/VolumetricFogInject_PS.hlsl", "PSMain", pixelProfile.c_str(), injectPS)) return false;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
        pso.pRootSignature  = m_volumetricFogRootSignature.Get();
        pso.VS              = { vs->GetBufferPointer(), vs->GetBufferSize() };
        pso.PS              = { ps->GetBufferPointer(), ps->GetBufferSize() };
        pso.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.BlendState      = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        // final = scene * T + S: the PS writes (S, T), so colour = src * ONE + dst * SRC_ALPHA.
        D3D12_RENDER_TARGET_BLEND_DESC& blend = pso.BlendState.RenderTarget[0];
        blend.BlendEnable    = TRUE;
        blend.SrcBlend       = D3D12_BLEND_ONE;
        blend.DestBlend      = D3D12_BLEND_SRC_ALPHA;
        blend.BlendOp        = D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha  = D3D12_BLEND_ZERO;
        blend.DestBlendAlpha = D3D12_BLEND_ONE;
        blend.BlendOpAlpha   = D3D12_BLEND_OP_ADD;
        pso.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT);
        pso.DepthStencilState.DepthEnable   = FALSE;
        pso.DepthStencilState.StencilEnable = FALSE;
        pso.InputLayout     = { nullptr, 0 };
        ApplyCommonPsoDefaults(pso);
        pso.NumRenderTargets = 1;
        pso.RTVFormats[0]   = DXGI_FORMAT_R16G16B16A16_FLOAT; // SceneColor
        hr = device.CreateGraphicsPipelineState(pso, m_volumetricFogPipelineState);
        if (FAILED(hr)) { LogFail("RenderPipelineStateCache: VolumetricFog CreateGraphicsPipelineState", hr); return false; }

        // Inject: same root signature and target format, colour writes off (it only writes the UAV).
        pso.PS = { injectPS->GetBufferPointer(), injectPS->GetBufferSize() };
        pso.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        pso.BlendState.RenderTarget[0].RenderTargetWriteMask = 0;
        hr = device.CreateGraphicsPipelineState(pso, m_volumetricFogInjectPipelineState);
        if (FAILED(hr)) { LogFail("RenderPipelineStateCache: VolumetricFogInject CreateGraphicsPipelineState", hr); return false; }
        return true;
    }
}
