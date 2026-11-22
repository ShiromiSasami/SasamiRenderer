// RenderPipelineStateCacheContactShadow.cpp
// Screen-space contact shadow mask + depth/normal-aware (bilateral) blur pipelines. One root signature
// shared by the mask pass and both blur directions; independent from the deferred lighting root signature.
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

    bool RenderPipelineStateCache::InitializeContactShadowPipelines(GraphicsDevice& device,
                                                                     const std::string& vertexProfile,
                                                                     const std::string& pixelProfile)
    {
        HRESULT hr = S_OK;

        auto createPso = [&](const char* label, const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
                              PipelineState& out) -> bool {
            hr = device.CreateGraphicsPipelineState(desc, out);
            if (FAILED(hr)) {
                std::string ctx = "RenderPipelineStateCache::InitializeContactShadowPipelines: CreateGraphicsPipelineState(";
                ctx += label;
                ctx += ")";
                LogFail(ctx.c_str(), hr);
                return false;
            }
            return true;
        };

        // -------------------------------------------------------------------------
        // Contact shadow root signature
        // [0] t0 - scene depth SRV            (PS only)
        // [1] t1 - GBuffer normal SRV (.w = camera distance)
        // [2] t2 - mask to blur (unused by the mask pass, still bound)
        // [3] b1 - LightCB                    (PS only, root CBV)
        // Static sampler: linear-wrap at s0, the sampler the contact march used in DeferredLighting.
        // -------------------------------------------------------------------------
        D3D12_DESCRIPTOR_RANGE ranges[3] = {};
        D3D12_ROOT_PARAMETER params[4] = {};
        for (UINT i = 0; i < 3; ++i) {
            ranges[i] = { D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, i, 0, D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND };
            params[i].ParameterType                       = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
            params[i].DescriptorTable.NumDescriptorRanges = 1;
            params[i].DescriptorTable.pDescriptorRanges   = &ranges[i];
            params[i].ShaderVisibility                    = D3D12_SHADER_VISIBILITY_PIXEL;
        }
        params[3].ParameterType             = D3D12_ROOT_PARAMETER_TYPE_CBV;
        params[3].Descriptor.ShaderRegister = 1;
        params[3].Descriptor.RegisterSpace  = 0;
        params[3].ShaderVisibility          = D3D12_SHADER_VISIBILITY_PIXEL;

        const D3D12_STATIC_SAMPLER_DESC sampler = MakeLinearWrapSampler(0);

        D3D12_ROOT_SIGNATURE_DESC rsDesc = {};
        rsDesc.NumParameters     = 4;
        rsDesc.pParameters       = params;
        rsDesc.NumStaticSamplers = 1;
        rsDesc.pStaticSamplers   = &sampler;
        rsDesc.Flags             = D3D12_ROOT_SIGNATURE_FLAG_NONE;

        {
            ComPtr<ID3DBlob> sig, sigErr;
            hr = D3D12SerializeRootSignature(&rsDesc, D3D_ROOT_SIGNATURE_VERSION_1, &sig, &sigErr);
            if (FAILED(hr)) {
                if (sigErr && sigErr->GetBufferPointer() && sigErr->GetBufferSize() > 0) {
                    DebugLog(static_cast<const char*>(sigErr->GetBufferPointer()));
                    DebugLog("\n");
                }
                LogFail("RenderPipelineStateCache: ContactShadow SerializeRootSignature", hr);
                return false;
            }
            hr = device.CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), m_contactShadowRootSignature);
            if (FAILED(hr)) { LogFail("RenderPipelineStateCache: ContactShadow CreateRootSignature", hr); return false; }
        }

        ComPtr<ID3DBlob> vs, maskPS, blurHPS, blurVPS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Effects/AmbientOcclusion/SSAO/SSAO_VS.hlsl", "VSMain", vertexProfile.c_str(), vs)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Lighting/ContactShadow/ContactShadowMask_PS.hlsl", "PSMain", pixelProfile.c_str(), maskPS)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Lighting/ContactShadow/ContactShadowBlur_PS.hlsl", "PSBlurH", pixelProfile.c_str(), blurHPS)) return false;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Lighting/ContactShadow/ContactShadowBlur_PS.hlsl", "PSBlurV", pixelProfile.c_str(), blurVPS)) return false;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC pso = {};
        pso.pRootSignature = m_contactShadowRootSignature.Get();
        pso.VS             = { vs->GetBufferPointer(), vs->GetBufferSize() };
        pso.RasterizerState = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
        pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        pso.BlendState     = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        pso.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT);
        pso.DepthStencilState.DepthEnable   = FALSE;
        pso.DepthStencilState.StencilEnable = FALSE;
        pso.InputLayout    = { nullptr, 0 };
        ApplyCommonPsoDefaults(pso);
        pso.NumRenderTargets = 1;
        pso.RTVFormats[0]  = DXGI_FORMAT_R8_UNORM;

        pso.PS = { maskPS->GetBufferPointer(), maskPS->GetBufferSize() };
        if (!createPso("ContactShadowMask", pso, m_contactShadowMaskPipelineState)) return false;
        pso.PS = { blurHPS->GetBufferPointer(), blurHPS->GetBufferSize() };
        if (!createPso("ContactShadowBlurH", pso, m_contactShadowBlurHPipelineState)) return false;
        pso.PS = { blurVPS->GetBufferPointer(), blurVPS->GetBufferSize() };
        if (!createPso("ContactShadowBlurV", pso, m_contactShadowBlurVPipelineState)) return false;

        // Screen-space toon outline (ToonEdgeRenderPass) shares this root signature (t2 = GBuffer specular
        // workflow there) and draws straight alpha onto SceneColor.
        ComPtr<ID3DBlob> toonEdgePS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Toon/ToonEdge_PS.hlsl", "PSMain", pixelProfile.c_str(), toonEdgePS)) return false;
        pso.PS = { toonEdgePS->GetBufferPointer(), toonEdgePS->GetBufferSize() };
        pso.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT; // SceneColor
        D3D12_RENDER_TARGET_BLEND_DESC& blend = pso.BlendState.RenderTarget[0];
        blend.BlendEnable = TRUE;
        blend.SrcBlend = D3D12_BLEND_SRC_ALPHA;
        blend.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
        blend.BlendOp = D3D12_BLEND_OP_ADD;
        blend.SrcBlendAlpha = D3D12_BLEND_ZERO;
        blend.DestBlendAlpha = D3D12_BLEND_ONE;
        blend.BlendOpAlpha = D3D12_BLEND_OP_ADD;
        if (!createPso("ToonEdge", pso, m_toonEdgePipelineState)) return false;
        return true;
    }

} // namespace SasamiEngine::Render
