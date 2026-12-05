// RenderPipelineStateCacheSkinned.cpp
// GPU-skinned mesh pipelines: opaque, GBuffer, transparent (+OIT, +backface-distance)
// and shadow (D32/D16) variants. Split out of Initialize() purely to keep that
// function from growing without bound; behaviour is identical to the inline code
// it replaced.
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Resources/RenderPipelineStateCacheLog.h"
#include "Renderer/Resources/ShaderBlobCache.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include <d3dcompiler.h>
#include <filesystem>
#include <string>
#include <windows.h>

import Sasami.Common;
#include "d3dx12.h"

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

    bool RenderPipelineStateCache::InitializeSkinnedPipelines(GraphicsDevice& device, const SkinnedPipelineInputs& inputs)
    {
        auto createPipelineState = [&](const char* label,
                                       const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
                                       PipelineState& outState) -> bool
        {
            HRESULT hr = device.CreateGraphicsPipelineState(desc, outState);
            if (FAILED(hr)) {
                std::string context = "RenderPipelineStateCache::Initialize: CreateGraphicsPipelineState(";
                context += label;
                context += ")";
                LogPipelineStateFailure(context.c_str(), hr, device.GetDevice());
                return false;
            }

            return true;
        };

        // -------------------------------------------------------------------------
        // Skinned mesh root signature: same first 16 params as m_rootSignature, then
        // [16] b3 bone CB (VS-only), [17] the material normal map table copied from
        // m_rootSignature[16] and [18] the emissive table copied from m_rootSignature[17].
        // The bone CB keeps index 16 so the skinned draw path's existing root-parameter
        // indices stay valid; the material tables are appended after it because
        // OpaqueGBuffer_PS (shared with the skinned GBuffer PSO) declares t17 and t18
        // (and t19, the face-shadow table copied from m_rootSignature[18] into [19]).
        // -------------------------------------------------------------------------
        RhiBindingRangeDesc skinnedBindings[20]{};
        for (int i = 0; i < 16; ++i) skinnedBindings[i] = inputs.bindings[i];
        skinnedBindings[17] = inputs.bindings[16];
        skinnedBindings[18] = inputs.bindings[17];
        skinnedBindings[19] = inputs.bindings[18]; // t19 face-shadow map
        skinnedBindings[16].type                 = RhiBindingType::ConstantBuffer;
        skinnedBindings[16].visibility           = RhiShaderStageFlags::Vertex;
        skinnedBindings[16].baseRegister         = 3; // b3
        skinnedBindings[16].inlineRootDescriptor = true;
        skinnedBindings[16].bufferResource       = true;

        RhiPipelineLayoutDesc skinnedLayoutDesc{};
        skinnedLayoutDesc.bindings = skinnedBindings;
        skinnedLayoutDesc.bindingCount = 20;
        skinnedLayoutDesc.staticSamplers = inputs.staticSamplers;
        skinnedLayoutDesc.staticSamplerCount = 2;
        skinnedLayoutDesc.allowInputAssembler = true;
        const RhiPipelineLayoutHandle skinnedLayout = device.CreateRhiPipelineLayout(skinnedLayoutDesc);
        m_skinnedRootLayout =
            skinnedLayout.IsValid() ? device.GetBindablePipelineLayoutHandle(skinnedLayout) : RhiPipelineLayoutHandle{};
        if (!m_skinnedRootLayout.IsValid()) {
            DebugLog("RenderPipelineStateCache: SkinnedMesh CreateRhiPipelineLayout failed\n");
            return false;
        }

        // Load/compile SkinnedMesh_VS.hlsl
        ComPtr<ID3DBlob> skinnedVS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Geometry/SkinnedMesh/SkinnedMesh_VS.hlsl", "VSMain",
                            inputs.vertexProfile.c_str(), skinnedVS)) {
            return false;
        }

        // Skinned vertex input layout (68 bytes): POSITION/NORMAL/COLOR/TEXCOORD/JOINTS_0/WEIGHTS_0
        D3D12_INPUT_ELEMENT_DESC skinnedInputLayout[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0,  0, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "JOINTS_",  0, DXGI_FORMAT_R8G8B8A8_UINT,      0, 48, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "WEIGHTS_", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 52, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
        };

        // Opaque skinned PSO
        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinned = inputs.psoDesc;
        psoSkinned.InputLayout    = { skinnedInputLayout, _countof(skinnedInputLayout) };
        psoSkinned.pRootSignature = GetSkinnedRootSignature();
        psoSkinned.VS             = { skinnedVS->GetBufferPointer(), skinnedVS->GetBufferSize() };
        if (!createPipelineState("SkinnedOpaque", psoSkinned, m_skinnedPipelineState)) { return false; }

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinnedGBuffer = inputs.psoGBuffer;
        psoSkinnedGBuffer.InputLayout = { skinnedInputLayout, _countof(skinnedInputLayout) };
        psoSkinnedGBuffer.pRootSignature = GetSkinnedRootSignature();
        psoSkinnedGBuffer.VS = { skinnedVS->GetBufferPointer(), skinnedVS->GetBufferSize() };
        if (!createPipelineState("SkinnedOpaqueGBuffer", psoSkinnedGBuffer, m_skinnedGBufferPipelineState)) { return false; }
        CreateCullVariants(device, "SkinnedOpaqueGBuffer", psoSkinnedGBuffer, m_skinnedGBufferCullVariants);

        // Transparent skinned PSO
        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinnedTransparent = psoSkinned;
        psoSkinnedTransparent.BlendState = inputs.transparentBlend;
        psoSkinnedTransparent.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        // Colour-only PS, for the same reason as the non-skinned transparent PSO.
        psoSkinnedTransparent.PS = { inputs.forwardColorOnlyPS->GetBufferPointer(), inputs.forwardColorOnlyPS->GetBufferSize() };
        psoSkinnedTransparent.NumRenderTargets = 1;
        for (UINT rtIndex = 1; rtIndex < 5; ++rtIndex)
            psoSkinnedTransparent.RTVFormats[rtIndex] = DXGI_FORMAT_UNKNOWN;
        if (!createPipelineState("SkinnedTransparent", psoSkinnedTransparent, m_skinnedTransparentPipelineState)) { return false; }

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinnedTransparentOit = psoSkinnedTransparent;
        psoSkinnedTransparentOit.PS = { inputs.transparentOitPS->GetBufferPointer(), inputs.transparentOitPS->GetBufferSize() };
        psoSkinnedTransparentOit.BlendState = inputs.oitBlend;
        psoSkinnedTransparentOit.NumRenderTargets = 2;
        psoSkinnedTransparentOit.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        psoSkinnedTransparentOit.RTVFormats[1] = DXGI_FORMAT_R16_FLOAT;
        for (UINT rtIndex = 2; rtIndex < 5; ++rtIndex) {
            psoSkinnedTransparentOit.RTVFormats[rtIndex] = DXGI_FORMAT_UNKNOWN;
        }
        if (!createPipelineState("SkinnedTransparentOIT", psoSkinnedTransparentOit, m_skinnedTransparentOitPipelineState)) { return false; }

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinnedTransparentBackfaceDistance = psoSkinnedTransparent;
        psoSkinnedTransparentBackfaceDistance.PS = { inputs.transparentBackfaceDistancePS->GetBufferPointer(), inputs.transparentBackfaceDistancePS->GetBufferSize() };
        psoSkinnedTransparentBackfaceDistance.RasterizerState = inputs.backfaceDistanceRast;
        psoSkinnedTransparentBackfaceDistance.BlendState = inputs.blendDesc;
        psoSkinnedTransparentBackfaceDistance.RTVFormats[0] = DXGI_FORMAT_R32_FLOAT;
        if (!createPipelineState("SkinnedTransparentBackfaceDistance", psoSkinnedTransparentBackfaceDistance, m_skinnedTransparentBackfaceDistancePipelineState)) { return false; }

        // Shadow skinned PSO (depth-only, same shadow rasterizer bias)
        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinnedShadow = {};
        psoSkinnedShadow.InputLayout    = { skinnedInputLayout, _countof(skinnedInputLayout) };
        psoSkinnedShadow.pRootSignature = GetSkinnedRootSignature();
        psoSkinnedShadow.VS             = { skinnedVS->GetBufferPointer(), skinnedVS->GetBufferSize() };
        psoSkinnedShadow.RasterizerState = inputs.shadowRast;
        psoSkinnedShadow.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        psoSkinnedShadow.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT);
        psoSkinnedShadow.DepthStencilState.DepthEnable = TRUE;
        // Reverse-Z: near=1.0, far=0.0, so a fragment passes when its depth is >= what's stored.
        psoSkinnedShadow.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        ApplyCommonPsoDefaults(psoSkinnedShadow);
        psoSkinnedShadow.NumRenderTargets = 0;
        psoSkinnedShadow.DSVFormat = DXGI_FORMAT_D32_FLOAT;
        if (!createPipelineState("SkinnedShadow", psoSkinnedShadow, m_skinnedShadowPipelineState)) { return false; }
        CreateCullVariants(device, "SkinnedShadow", psoSkinnedShadow, m_skinnedShadowCullVariants);

        // D16_UNORM DSV版(スポット/ポイントライトの512x512シャドウマップ用)。
        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinnedShadowD16 = psoSkinnedShadow;
        psoSkinnedShadowD16.DSVFormat = DXGI_FORMAT_D16_UNORM;
        psoSkinnedShadowD16.RasterizerState = inputs.pointSpotShadowRast;
        if (!createPipelineState("SkinnedShadowD16", psoSkinnedShadowD16, m_skinnedShadowD16PipelineState)) { return false; }
        CreateCullVariants(device, "SkinnedShadowD16", psoSkinnedShadowD16, m_skinnedShadowD16CullVariants);

        // Alpha-tested (glTF MASK) variants. SkinnedMesh_VS already outputs the UV and colour that
        // ShadowAlphaMask_PS reads, so only the PS is added.
        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinnedShadowAlphaMask = psoSkinnedShadow;
        psoSkinnedShadowAlphaMask.PS = { inputs.shadowAlphaMaskPS->GetBufferPointer(), inputs.shadowAlphaMaskPS->GetBufferSize() };
        if (!createPipelineState("SkinnedShadowAlphaMask", psoSkinnedShadowAlphaMask, m_skinnedShadowAlphaMaskPipelineState)) { return false; }

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinnedShadowAlphaMaskD16 = psoSkinnedShadowD16;
        psoSkinnedShadowAlphaMaskD16.PS = psoSkinnedShadowAlphaMask.PS;
        if (!createPipelineState("SkinnedShadowAlphaMaskD16", psoSkinnedShadowAlphaMaskD16, m_skinnedShadowAlphaMaskD16PipelineState)) { return false; }

        // Toon inverted-hull outline: the static ToonOutline state (front cull, SceneColor only) with the
        // skinned VS, layout and root signature. No outline-normal stream for skinned meshes.
        ComPtr<ID3DBlob> skinnedToonOutlineVS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Toon/ToonOutlineSkinned_VS.hlsl", "VSMain",
                            inputs.vertexProfile.c_str(), skinnedToonOutlineVS)) {
            return false;
        }
        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinnedToonOutline = inputs.psoToonOutline;
        psoSkinnedToonOutline.InputLayout    = { skinnedInputLayout, _countof(skinnedInputLayout) };
        psoSkinnedToonOutline.pRootSignature = GetSkinnedRootSignature();
        psoSkinnedToonOutline.VS = { skinnedToonOutlineVS->GetBufferPointer(), skinnedToonOutlineVS->GetBufferSize() };
        if (!createPipelineState("SkinnedToonOutline", psoSkinnedToonOutline, m_skinnedToonOutlinePipelineState)) { return false; }

        return true;
    }

} // namespace SasamiEngine::Renderer::Resources
