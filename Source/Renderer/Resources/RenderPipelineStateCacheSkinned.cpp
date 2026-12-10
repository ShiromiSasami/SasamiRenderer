// RenderPipelineStateCacheSkinned.cpp
// GPU-skinned mesh pipelines: GBuffer, transparent (+OIT, +backface-distance)
// and shadow (D32/D16) variants. Split out of Initialize() to keep that function
// from growing without bound. GBuffer, shadow, backface distance and toon outline
// go through IRhiDevice; the GBuffer desc is a copy of the static one with the
// skinned VS and layout. Transparent and OIT are still D3D12 descs.
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Resources/RenderPipelineStateCacheLog.h"
#include "Renderer/Meshes/SkinnedVertex.h"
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

        // Same 68-byte layout for the IRhiDevice pipelines below.
        RhiVertexAttributeDesc attributes[6]{};
        attributes[0] = { "POSITION", 0, RhiFormat::R32G32B32Float, 0, offsetof(SkinnedVertex, position) };
        attributes[1] = { "NORMAL", 0, RhiFormat::R32G32B32Float, 0, offsetof(SkinnedVertex, normal) };
        attributes[2] = { "COLOR", 0, RhiFormat::R32G32B32A32Float, 0, offsetof(SkinnedVertex, color) };
        attributes[3] = { "TEXCOORD", 0, RhiFormat::R32G32Float, 0, offsetof(SkinnedVertex, uv) };
        attributes[4] = { "JOINTS_", 0, RhiFormat::R8G8B8A8UInt, 0, offsetof(SkinnedVertex, boneIndices) };
        attributes[5] = { "WEIGHTS_", 0, RhiFormat::R32G32B32A32Float, 0, offsetof(SkinnedVertex, boneWeights) };
        RhiVertexBindingDesc vertexBinding{};
        vertexBinding.stride = sizeof(SkinnedVertex);

        // Base of the skinned transparent descs below; not built into a PSO of its own (nothing binds
        // an opaque forward skinned PSO, the skinned opaque path is the GBuffer one).
        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoSkinned = inputs.psoDesc;
        psoSkinned.InputLayout    = { skinnedInputLayout, _countof(skinnedInputLayout) };
        psoSkinned.pRootSignature = GetSkinnedRootSignature();
        psoSkinned.VS             = { skinnedVS->GetBufferPointer(), skinnedVS->GetBufferSize() };

        // Skinned GBuffer, built through IRhiDevice (todo083 phase 1): the static GBuffer state
        // (OpaqueGBuffer_PS, five targets, D32, cull none) with the skinned VS, vertex and layout.
        // The members hold the encoder-bindable handles; a failed cull variant stays invalid and
        // SelectCull falls back to the cull-none base.
        {
            RhiShaderModuleDesc gbufferShaders[2]{};
            gbufferShaders[0].bytecode = skinnedVS->GetBufferPointer();
            gbufferShaders[0].bytecodeSize = skinnedVS->GetBufferSize();
            gbufferShaders[0].entryPoint = "VSMain";
            gbufferShaders[0].stage = RhiShaderStageFlags::Vertex;
            gbufferShaders[1] = inputs.gbufferDesc.shaders[1]; // OpaqueGBuffer_PS

            RhiGraphicsPipelineDesc gbufferDesc = inputs.gbufferDesc;
            gbufferDesc.layout = skinnedLayout;
            gbufferDesc.shaders = gbufferShaders;
            gbufferDesc.vertexAttributes = attributes;
            gbufferDesc.vertexAttributeCount = 6;
            gbufferDesc.vertexBindings = &vertexBinding;
            gbufferDesc.vertexBindingCount = 1;
            if (!CreateBindablePipeline(device, "SkinnedOpaqueGBuffer", gbufferDesc, m_skinnedGBufferPipeline)) { return false; }
            CreateBindableCullVariants(device, "SkinnedOpaqueGBuffer", gbufferDesc, m_skinnedGBufferCullVariants);
        }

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

        // Skinned backface distance and toon outline, built through IRhiDevice (todo083 phase 1): the
        // static TransparentBackfaceDistance / ToonOutline state (createMeshOverlayPso in
        // RenderPipelineStateCache.cpp: front cull, GREATER_EQUAL against D32, one colour target, no
        // blend) with the skinned VS, vertex and layout. No outline-normal stream for skinned meshes.
        auto createSkinnedOverlayPipeline = [&](const char* label, ID3DBlob* vs, ID3DBlob* ps, bool depthWrite,
                                                RhiFormat colorFormat, RhiPipelineHandle& outBindable) -> bool {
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
            desc.layout = skinnedLayout;
            desc.shaders = shaders;
            desc.shaderCount = 2;
            desc.vertexAttributes = attributes;
            desc.vertexAttributeCount = 6;
            desc.vertexBindings = &vertexBinding;
            desc.vertexBindingCount = 1;
            desc.raster.cullMode = RhiCullMode::Front;
            desc.depthStencil.depthWriteEnabled = depthWrite;
            desc.depthStencil.depthCompare = RhiCompareOp::GreaterEqual;
            desc.colorFormats = &colorFormat;
            desc.colorFormatCount = 1;
            desc.depthStencilFormat = RhiFormat::D32Float;
            return CreateBindablePipeline(device, label, desc, outBindable);
        };

        // Back faces only, depth tested without writes, R32_FLOAT distance target.
        if (!createSkinnedOverlayPipeline("SkinnedTransparentBackfaceDistance", skinnedVS.Get(),
                                          inputs.transparentBackfaceDistancePS.Get(), false, RhiFormat::R32Float,
                                          m_skinnedTransparentBackfaceDistancePipeline)) { return false; }

        // Shadow skinned pipelines (depth-only, same shadow rasterizer bias), built through IRhiDevice
        // (todo083 phase 1) like the static shadow ones; the members borrow the bindable D3D12 pointers.
        {
            RhiShaderModuleDesc shaders[2]{};
            shaders[0].bytecode = skinnedVS->GetBufferPointer();
            shaders[0].bytecodeSize = skinnedVS->GetBufferSize();
            shaders[0].entryPoint = "VSMain";
            shaders[0].stage = RhiShaderStageFlags::Vertex;
            shaders[1].bytecode = inputs.shadowAlphaMaskPS->GetBufferPointer();
            shaders[1].bytecodeSize = inputs.shadowAlphaMaskPS->GetBufferSize();
            shaders[1].entryPoint = "PSMain";
            shaders[1].stage = RhiShaderStageFlags::Pixel;

            RhiGraphicsPipelineDesc shadowDesc{};
            shadowDesc.layout = skinnedLayout;
            shadowDesc.shaders = shaders;
            shadowDesc.shaderCount = 1;
            shadowDesc.vertexAttributes = attributes;
            shadowDesc.vertexAttributeCount = 6;
            shadowDesc.vertexBindings = &vertexBinding;
            shadowDesc.vertexBindingCount = 1;
            shadowDesc.raster = inputs.shadowRaster;
            // Reverse-Z: near=1.0, far=0.0, so a fragment passes when its depth is >= what's stored.
            shadowDesc.depthStencil.depthCompare = RhiCompareOp::GreaterEqual;
            shadowDesc.depthStencilFormat = RhiFormat::D32Float;

            // Back / front variants for `render.cull`: optional, a failed one leaves nullptr and
            // SelectCull falls back to the cull-none base.
            if (!CreateBorrowedPipeline(device, "SkinnedShadow", shadowDesc, m_skinnedShadowPipelineState)) { return false; }
            CreateBorrowedCullVariants(device, "SkinnedShadow", shadowDesc, m_skinnedShadowCullVariants);

            // D16_UNORM DSV版(スポット/ポイントライトの512x512シャドウマップ用)。
            RhiGraphicsPipelineDesc shadowD16Desc = shadowDesc;
            shadowD16Desc.depthStencilFormat = RhiFormat::D16UNorm;
            shadowD16Desc.raster = inputs.pointSpotShadowRaster;
            if (!CreateBorrowedPipeline(device, "SkinnedShadowD16", shadowD16Desc, m_skinnedShadowD16PipelineState)) { return false; }
            CreateBorrowedCullVariants(device, "SkinnedShadowD16", shadowD16Desc, m_skinnedShadowD16CullVariants);

            // Alpha-tested (glTF MASK) variants. SkinnedMesh_VS already outputs the UV and colour that
            // ShadowAlphaMask_PS reads, so only the PS is added.
            RhiGraphicsPipelineDesc shadowAlphaMaskDesc = shadowDesc;
            shadowAlphaMaskDesc.shaderCount = 2;
            if (!CreateBorrowedPipeline(device, "SkinnedShadowAlphaMask", shadowAlphaMaskDesc, m_skinnedShadowAlphaMaskPipelineState)) { return false; }

            RhiGraphicsPipelineDesc shadowAlphaMaskD16Desc = shadowD16Desc;
            shadowAlphaMaskD16Desc.shaderCount = 2;
            if (!CreateBorrowedPipeline(device, "SkinnedShadowAlphaMaskD16", shadowAlphaMaskD16Desc, m_skinnedShadowAlphaMaskD16PipelineState)) { return false; }
        }

        // Toon inverted-hull outline: SceneColor only, writes depth like the static one.
        ComPtr<ID3DBlob> skinnedToonOutlineVS;
        if (!LoadShaderBlob(m_shaderBlobCache, L"Raster/Toon/ToonOutlineSkinned_VS.hlsl", "VSMain",
                            inputs.vertexProfile.c_str(), skinnedToonOutlineVS)) {
            return false;
        }
        if (!createSkinnedOverlayPipeline("SkinnedToonOutline", skinnedToonOutlineVS.Get(), inputs.toonOutlinePS.Get(),
                                          true, RhiFormat::R16G16B16A16Float, m_skinnedToonOutlinePipeline)) { return false; }

        return true;
    }

} // namespace SasamiEngine::Renderer::Resources
