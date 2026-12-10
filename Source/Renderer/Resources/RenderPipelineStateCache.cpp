#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Meshes/Vertex.h"
#include "Renderer/Resources/RenderPipelineStateCacheLog.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/Resources/ShadowRasterizerState.h"

#include <array>
#include <cstddef>
#include <d3dcompiler.h>
#include <cstdio>
#include <filesystem>
#include <string>
#include <windows.h>

import Sasami.Common;

#pragma comment(lib, "d3dcompiler.lib")

namespace SasamiEngine::inline Renderer::Resources
{
    using Microsoft::WRL::ComPtr;

    namespace
    {
        struct ShaderSpec
        {
            const wchar_t* sourceRelativePath = nullptr;
            const char* entry = nullptr;
            const char* target = nullptr;
            ComPtr<ID3DBlob>* output = nullptr;
        };

    }

    bool RenderPipelineStateCache::CreateBorrowedPipeline(GraphicsDevice& device, const char* label,
                                                          const RhiGraphicsPipelineDesc& desc,
                                                          ID3D12PipelineState*& outBorrowed)
    {
        RhiPipelineHandle bindable{};
        if (!CreateBindablePipeline(device, label, desc, bindable)) {
            return false;
        }
        outBorrowed = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
        return true;
    }

    bool RenderPipelineStateCache::CreateBindablePipeline(GraphicsDevice& device, const char* label,
                                                          const RhiGraphicsPipelineDesc& desc,
                                                          RhiPipelineHandle& outBindable)
    {
        const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(desc);
        outBindable = pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
        if (!outBindable.IsValid()) {
            std::string msg = "RenderPipelineStateCache::Initialize: ";
            msg += label;
            msg += " CreateRhiGraphicsPipeline failed\n";
            DebugLog(msg.c_str());
            return false;
        }
        return true;
    }

    void RenderPipelineStateCache::CreateBindableCullVariants(GraphicsDevice& device, const char* label,
                                                              const RhiGraphicsPipelineDesc& desc,
                                                              RhiPipelineHandle (&variants)[2])
    {
        static constexpr RhiCullMode kModes[2] = { RhiCullMode::Back, RhiCullMode::Front };
        for (int i = 0; i < 2; ++i) {
            RhiGraphicsPipelineDesc variantDesc = desc;
            variantDesc.raster.cullMode = kModes[i];
            std::string variantLabel = label;
            variantLabel += i == 0 ? " (cull back)" : " (cull front)";
            CreateBindablePipeline(device, variantLabel.c_str(), variantDesc, variants[i]);
        }
    }

    void RenderPipelineStateCache::CreateBorrowedCullVariants(GraphicsDevice& device, const char* label,
                                                              const RhiGraphicsPipelineDesc& desc,
                                                              ID3D12PipelineState* (&variants)[2])
    {
        RhiPipelineHandle bindable[2]{};
        CreateBindableCullVariants(device, label, desc, bindable);
        for (int i = 0; i < 2; ++i) {
            if (bindable[i].IsValid()) {
                variants[i] = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable[i].id));
            }
        }
    }

    bool RenderPipelineStateCache::Initialize(GraphicsDevice& device)
    {
        ScopedPerfTimer perfTimer("RenderPipelineStateCache::Initialize");
        const std::string configuredShaderModel = ShaderCompilationService::GetConfiguredShaderModel();
        const std::string shaderModel = ShaderCompilationService::ResolveEffectiveShaderModel(device.GetDevice(), configuredShaderModel);

        // Main root signature, built through IRhiDevice (todo083 phase 1). The binding index is the
        // root parameter index the passes bind by; the layout matches the hand-written D3D12 one it
        // replaced (ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT, all tables PS-only unless noted):
        // [0] t0 material, [1] t1 shadow map, [2] b0 camera CB (root CBV, all stages: VS/HS/DS/GS),
        // [3] b1 (root CBV, VS+PS), [4] t2-t3 lights, [5] t4-t6 IBL, [6] t7 AO, [7] t8 reflection,
        // [8] t9 SSAO, [9] b2 GI probe grid (root CBV), [10] t10 GI probe SH data (root SRV),
        // [11] t11 scene depth (contact shadows), [12] t12 spot shadow map, [13] t13 VSM shadow array,
        // [14] t14 transparent backface distance, [15] t15 point light cube shadow (Texture2DArray),
        // [16] t17 material normal map (flat-normal fallback; t5/t6 are taken by the IBL range),
        // [17] t18 material emissive map (white fallback), [18] t19 SDF face-shadow threshold map
        // (white fallback, read only by toonFaceShadow materials in OpaqueGBuffer_PS).
        // The skinned layout (InitializeSkinnedPipelines) reuses these bindings and samplers. The
        // vertex / tessellation GBuffer PSOs use the smaller GBuffer-fill layout below instead.
        RhiBindingRangeDesc mainBindings[19]{};
        {
            const uint32_t tableRegisters[19] = { 0, 1, 0, 0, 2, 4, 7, 8, 9, 0, 0, 11, 12, 13, 14, 15, 17, 18, 19 };
            for (uint32_t i = 0; i < 19; ++i) {
                mainBindings[i].type = RhiBindingType::ShaderResource;
                mainBindings[i].visibility = RhiShaderStageFlags::Pixel;
                mainBindings[i].baseRegister = tableRegisters[i];
            }
            mainBindings[4].descriptorCount = 2;
            mainBindings[5].descriptorCount = 3;
            auto rootDescriptor = [&](uint32_t index, RhiBindingType type, uint32_t baseRegister) {
                mainBindings[index].type = type;
                mainBindings[index].baseRegister = baseRegister;
                mainBindings[index].inlineRootDescriptor = true;
                mainBindings[index].bufferResource = true;
            };
            rootDescriptor(2, RhiBindingType::ConstantBuffer, 0);
            rootDescriptor(3, RhiBindingType::ConstantBuffer, 1);
            rootDescriptor(9, RhiBindingType::ConstantBuffer, 2);
            rootDescriptor(10, RhiBindingType::ShaderResource, 10);
            mainBindings[2].visibility = RhiShaderStageFlags::All;
            mainBindings[3].visibility = RhiShaderStageFlags::All;
        }

        // s0 = general sampling (8x anisotropic, wrap, whole mip chain; MakeLinearWrapSampler),
        // s1 = shadow-map depth comparison for PCF (clamp, GreaterEqual for reverse-Z).
        RhiStaticSamplerDesc mainSamplers[2]{};
        mainSamplers[0].shaderRegister = 0;
        mainSamplers[0].maxAnisotropy = 8;
        mainSamplers[0].maxLod = RHI_SAMPLER_LOD_UNCLAMPED;
        mainSamplers[1].shaderRegister = 1;
        mainSamplers[1].comparison = true;
        mainSamplers[1].compareOp = RhiCompareOp::GreaterEqual;
        mainSamplers[1].clamp = true;
        mainSamplers[1].maxLod = RHI_SAMPLER_LOD_UNCLAMPED;

        // Device-side handle (CreateRhiGraphicsPipeline takes this one, m_rootLayout is its bindable form).
        RhiPipelineLayoutHandle mainLayout{};
        {
            RhiPipelineLayoutDesc mainLayoutDesc{};
            mainLayoutDesc.bindings = mainBindings;
            mainLayoutDesc.bindingCount = 19;
            mainLayoutDesc.staticSamplers = mainSamplers;
            mainLayoutDesc.staticSamplerCount = 2;
            mainLayoutDesc.allowInputAssembler = true;
            mainLayout = device.CreateRhiPipelineLayout(mainLayoutDesc);
            m_rootLayout = mainLayout.IsValid() ? device.GetBindablePipelineLayoutHandle(mainLayout) : RhiPipelineLayoutHandle{};
            if (!m_rootLayout.IsValid()) {
                DebugLog("RenderPipelineStateCache::Initialize: main CreateRhiPipelineLayout failed\n");
                return false;
            }
        }

        // GBuffer-fill layout (todo182): only what the vertex / tessellation GBuffer PSOs read, so the
        // fill pass no longer carries the main layout's light / shadow / IBL / GI parameters. Indices
        // are GBUFFER_MATERIAL_SLOTS; b0 and b1 are visible to every stage like in the main layout
        // (the tessellation HS/DS read both; b1 carries the GBuffer PS's mip bias, u_temporalParams).
        RhiPipelineLayoutHandle gbufferLayout{};
        {
            RhiBindingRangeDesc gbufferBindings[GBUFFER_BINDING_COUNT]{};
            auto table = [&](uint32_t index, uint32_t baseRegister) {
                gbufferBindings[index].visibility = RhiShaderStageFlags::Pixel;
                gbufferBindings[index].baseRegister = baseRegister;
            };
            auto rootCbv = [&](uint32_t index, uint32_t baseRegister) {
                gbufferBindings[index].type = RhiBindingType::ConstantBuffer;
                gbufferBindings[index].baseRegister = baseRegister;
                gbufferBindings[index].inlineRootDescriptor = true;
                gbufferBindings[index].bufferResource = true;
            };
            const MaterialBindingSlots& slots = GBUFFER_MATERIAL_SLOTS;
            table(slots.albedo, 0);
            rootCbv(slots.cameraCb, 0);
            rootCbv(slots.lightCb, 1);
            table(slots.occlusion, 7);
            table(slots.normal, 17);
            table(slots.emissive, 18);
            table(slots.faceShadow, 19);

            RhiPipelineLayoutDesc gbufferLayoutDesc{};
            gbufferLayoutDesc.bindings = gbufferBindings;
            gbufferLayoutDesc.bindingCount = GBUFFER_BINDING_COUNT;
            gbufferLayoutDesc.staticSamplers = mainSamplers;
            gbufferLayoutDesc.staticSamplerCount = 2;
            gbufferLayoutDesc.allowInputAssembler = true;
            gbufferLayout = device.CreateRhiPipelineLayout(gbufferLayoutDesc);
            m_gbufferLayout = gbufferLayout.IsValid() ? device.GetBindablePipelineLayoutHandle(gbufferLayout) : RhiPipelineLayoutHandle{};
            if (!m_gbufferLayout.IsValid()) {
                DebugLog("RenderPipelineStateCache::Initialize: GBuffer CreateRhiPipelineLayout failed\n");
                return false;
            }
        }
        HRESULT hr = S_OK;

        // Resolve shader blobs from precompiled CSO first, then compile only stale/missing ones.
        ComPtr<ID3DBlob> vertexShader;
        ComPtr<ID3DBlob> pixelShader;
        ComPtr<ID3DBlob> gbufferPixelShader;
        ComPtr<ID3DBlob> forwardColorOnlyPS;
        ComPtr<ID3DBlob> deferredLightingPixelShader;
        ComPtr<ID3DBlob> deferredLightingSubsurfacePixelShader;
        ComPtr<ID3DBlob> gbufferDebugPixelShader;
        ComPtr<ID3DBlob> skyboxVS;
        ComPtr<ID3DBlob> skyboxHdrPS;
        ComPtr<ID3DBlob> skyboxLdrPS;
        ComPtr<ID3DBlob> tessVS, tessHS, tessDS, tessGS, tessDebugDS;
        ComPtr<ID3DBlob> tessDebugGBufferPS;
        ComPtr<ID3DBlob> ssaoVS;
        ComPtr<ID3DBlob> ssaoPS;
        ComPtr<ID3DBlob> ssaoBlurPS;
        ComPtr<ID3DBlob> proceduralSkyPS;
        ComPtr<ID3DBlob> rayMarchVS;
        ComPtr<ID3DBlob> rayMarchPS;
        ComPtr<ID3DBlob> volumetricCloudVS;
        ComPtr<ID3DBlob> volumetricCloudPS;
        ComPtr<ID3DBlob> swrtReflectionCompositePS;
        ComPtr<ID3DBlob> toneMapPS;
        ComPtr<ID3DBlob> fxaaPS;
        ComPtr<ID3DBlob> lightShaftPS;
        ComPtr<ID3DBlob> watercolorPS;
        ComPtr<ID3DBlob> depthSplitPS;
        ComPtr<ID3DBlob> motionVectorPS;
        ComPtr<ID3DBlob> bloomDownsamplePS;
        ComPtr<ID3DBlob> bloomUpsamplePS;
        ComPtr<ID3DBlob> autoExposureMeterPS;
        ComPtr<ID3DBlob> lensFlarePS;
        ComPtr<ID3DBlob> lensFlareRtVS;
        ComPtr<ID3DBlob> lensFlareRtPS;
        ComPtr<ID3DBlob> transparentBackfaceDistancePS;
        ComPtr<ID3DBlob> transparentOitPS;
        ComPtr<ID3DBlob> transparentOitCompositePS;
        ComPtr<ID3DBlob> shadowVsmPS;
        ComPtr<ID3DBlob> shadowDepthVS;
        ComPtr<ID3DBlob> shadowAlphaMaskPS;
        ComPtr<ID3DBlob> shadowVsmBlurHCS;
        ComPtr<ID3DBlob> shadowVsmBlurVCS;
        ComPtr<ID3DBlob> toonOutlineVS;
        ComPtr<ID3DBlob> toonOutlinePS;
        ComPtr<ID3DBlob> wireframeVS;
        ComPtr<ID3DBlob> wireframePS;
        ComPtr<ID3DBlob> deferredDecalVS;
        ComPtr<ID3DBlob> deferredDecalPS;
        auto loadOrCompileShader = [&](const ShaderSpec& spec) -> bool
        {
            const std::filesystem::path sourcePath = ShaderCompilationService::ResolveShaderPath(spec.sourceRelativePath);
            const std::filesystem::path compiledPath = ShaderCompilationService::ResolveCompiledShaderPath(sourcePath, spec.entry, spec.target);
            spec.output->Reset();

            *spec.output = m_shaderBlobCache.GetOrResolve(compiledPath.wstring(), [&]() -> ComPtr<ID3DBlob>
            {
                ComPtr<ID3DBlob> blob;
                if (ShaderCompilationService::IsCompiledShaderUpToDate(compiledPath, sourcePath)) {
                    const HRESULT readHr = D3DReadFileToBlob(compiledPath.c_str(), blob.GetAddressOf());
                    if (SUCCEEDED(readHr)) {
                        ShaderCompilationService::LogShaderResolveMessage(sourcePath, spec.entry, spec.target, "loaded precompiled shader", compiledPath);
                        return blob;
                    }

                    ShaderCompilationService::LogShaderResolveMessage(sourcePath, spec.entry, spec.target, "failed to read precompiled shader, falling back to runtime compile", compiledPath);
                } else {
                    ShaderCompilationService::LogShaderResolveMessage(sourcePath, spec.entry, spec.target, "precompiled shader missing or stale, runtime compiling", compiledPath);
                }

                ScopedPerfTimer::Timestamp compileStart = ScopedPerfTimer::Now();
                const bool compileSucceeded = ShaderCompilationService::CompileShader(sourcePath, spec.entry, spec.target, blob);
                const ScopedPerfTimer::Timestamp compileEnd = ScopedPerfTimer::Now();

                std::string perfLabel = "RenderPipelineStateCache::CompileShader ";
                perfLabel += sourcePath.filename().string();
                perfLabel += " (";
                perfLabel += spec.entry;
                perfLabel += "/";
                perfLabel += spec.target;
                perfLabel += ")";
                ScopedPerfTimer::LogMilliseconds(perfLabel.c_str(),
                               ScopedPerfTimer::ElapsedMilliseconds(compileStart, compileEnd));

                if (!compileSucceeded) {
                    std::string msg = "RenderPipelineStateCache::Initialize: shader compile failed: ";
                    msg += sourcePath.string();
                    msg += "\n";
                    DebugLogDialog(msg.c_str(), L"Shader Initialize Error", MB_OK | MB_ICONERROR);
                    return ComPtr<ID3DBlob>();
                }

                std::error_code ec;
                std::filesystem::create_directories(compiledPath.parent_path(), ec);
                if (!ec) {
                    const HRESULT writeHr = D3DWriteBlobToFile(blob.Get(), compiledPath.c_str(), TRUE);
                    if (FAILED(writeHr)) {
                        ShaderCompilationService::LogShaderResolveMessage(sourcePath, spec.entry, spec.target, "compiled shader could not be written", compiledPath);
                    } else {
                        ShaderCompilationService::LogShaderResolveMessage(sourcePath, spec.entry, spec.target, "runtime compiled shader and updated cache", compiledPath);
                    }
                } else {
                    ShaderCompilationService::LogShaderResolveMessage(sourcePath, spec.entry, spec.target, "cache directory creation failed; keeping runtime blob only", compiledPath);
                }

                return blob;
            });

            return spec.output->Get() != nullptr;
        };

        // Skybox PS split:
        // - Skybox_PS.hlsl      : LDR cubemap path (direct sample)
        // - Skybox_HDR_PS.hlsl  : HDR cubemap path (tone map + gamma)
        const std::string vertexProfile = "vs_" + shaderModel;
        const std::string pixelProfile = "ps_" + shaderModel;
        const std::string hullProfile = "hs_" + shaderModel;
        const std::string domainProfile = "ds_" + shaderModel;
        const std::string geometryProfile = "gs_" + shaderModel;
        const std::string computeProfile = "cs_" + shaderModel;
        // Size deduced from the initialiser list: a hard-coded count silently leaves a
        // value-initialised (null path) element behind when an entry is removed, which
        // then faults in loadOrCompileShader.
        const auto shaderSpecs = std::to_array<ShaderSpec>({
            { L"Raster/Lighting/PBR/CookTorranceGGX_VS.hlsl", "VSMain", vertexProfile.c_str(), &vertexShader },
            { L"Raster/Lighting/PBR/CookTorranceGGX_PS.hlsl", "PSMain", pixelProfile.c_str(), &pixelShader },
            { L"Raster/Geometry/OpaqueGBuffer/OpaqueGBuffer_PS.hlsl", "PSMain", pixelProfile.c_str(), &gbufferPixelShader },
            { L"Raster/Lighting/PBR/CookTorranceGGX_PS.hlsl", "PSMainColorOnly", pixelProfile.c_str(), &forwardColorOnlyPS },
            { L"Raster/Lighting/Deferred/DeferredLighting_PS.hlsl", "PSMain", pixelProfile.c_str(), &deferredLightingPixelShader },
            { L"Raster/Lighting/Deferred/DeferredLighting_PS.hlsl", "PSMainSubsurface", pixelProfile.c_str(), &deferredLightingSubsurfacePixelShader },
            { L"Debug/GBuffer/GBufferDebug_PS.hlsl", "PSMain", pixelProfile.c_str(), &gbufferDebugPixelShader },
            { L"Effects/Sky/Skybox/Skybox_VS.hlsl", "VSMain", vertexProfile.c_str(), &skyboxVS },
            { L"Effects/Sky/Skybox/Skybox_HDR_PS.hlsl", "PSMain", pixelProfile.c_str(), &skyboxHdrPS },
            { L"Effects/Sky/Skybox/Skybox_PS.hlsl", "PSMain", pixelProfile.c_str(), &skyboxLdrPS },
            { L"Raster/Geometry/Tessellation/Tessellation_VS.hlsl", "VSMain", vertexProfile.c_str(), &tessVS },
            { L"Raster/Geometry/Tessellation/Tessellation_HS.hlsl", "HSMain", hullProfile.c_str(), &tessHS },
            { L"Raster/Geometry/Tessellation/Tessellation_DS.hlsl", "DSMain", domainProfile.c_str(), &tessDS },
            { L"Raster/Geometry/Tessellation/Tessellation_GS.hlsl", "GSMain", geometryProfile.c_str(), &tessGS },
            { L"Raster/Geometry/Tessellation/Tessellation_Debug_DS.hlsl", "DSMain", domainProfile.c_str(), &tessDebugDS },
            { L"Raster/Geometry/Tessellation/Tessellation_Debug_GBuffer_PS.hlsl", "PSMain", pixelProfile.c_str(), &tessDebugGBufferPS },
            { L"Effects/AmbientOcclusion/SSAO/SSAO_VS.hlsl", "VSMain", vertexProfile.c_str(), &ssaoVS },
            { L"Effects/AmbientOcclusion/SSAO/SSAO_PS.hlsl", "PSMain", pixelProfile.c_str(), &ssaoPS },
            { L"Effects/AmbientOcclusion/SSAO/SSAO_Blur_PS.hlsl", "PSMain", pixelProfile.c_str(), &ssaoBlurPS },
            { L"Effects/Sky/ProceduralSky/ProceduralSky_PS.hlsl", "PSMain", pixelProfile.c_str(), &proceduralSkyPS },
            { L"Effects/Volumetric/Cloud/VolumetricCloud_VS.hlsl", "VSMain", vertexProfile.c_str(), &volumetricCloudVS },
            { L"Effects/Volumetric/Cloud/VolumetricCloud_PS.hlsl", "PSMain", pixelProfile.c_str(), &volumetricCloudPS },
            { L"RayTracing/SWRT/SWRT_ReflectionComposite_PS.hlsl", "PSMain", pixelProfile.c_str(), &swrtReflectionCompositePS },
            { L"Effects/PostProcess/ToneMap_PS.hlsl", "PSMain", pixelProfile.c_str(), &toneMapPS },
            { L"Effects/PostProcess/FXAA_PS.hlsl", "PSMain", pixelProfile.c_str(), &fxaaPS },
            { L"Effects/PostProcess/LightShaft_PS.hlsl", "PSMain", pixelProfile.c_str(), &lightShaftPS },
            { L"Effects/PostProcess/Watercolor_PS.hlsl", "PSMain", pixelProfile.c_str(), &watercolorPS },
            { L"Effects/PostProcess/DepthSplit_PS.hlsl", "PSMain", pixelProfile.c_str(), &depthSplitPS },
            { L"Effects/PostProcess/MotionVector_PS.hlsl", "PSMain", pixelProfile.c_str(), &motionVectorPS },
            { L"Effects/PostProcess/BloomDownsample_PS.hlsl", "PSMain", pixelProfile.c_str(), &bloomDownsamplePS },
            { L"Effects/PostProcess/BloomUpsample_PS.hlsl", "PSMain", pixelProfile.c_str(), &bloomUpsamplePS },
            { L"Effects/PostProcess/AutoExposureMeter_PS.hlsl", "PSMain", pixelProfile.c_str(), &autoExposureMeterPS },
            { L"Effects/PostProcess/LensFlare_PS.hlsl", "PSMain", pixelProfile.c_str(), &lensFlarePS },
            { L"Effects/PostProcess/LensFlareRayTraced_VS.hlsl", "VSMain", vertexProfile.c_str(), &lensFlareRtVS },
            { L"Effects/PostProcess/LensFlareRayTraced_PS.hlsl", "PSMain", pixelProfile.c_str(), &lensFlareRtPS },
            { L"Effects/RayMarch/RayMarch_VS.hlsl", "VSMain", vertexProfile.c_str(), &rayMarchVS },
            { L"Effects/RayMarch/RayMarch_PS.hlsl", "PSMain", pixelProfile.c_str(), &rayMarchPS },
            { L"Raster/Transparency/TransparentBackfaceDistance_PS.hlsl", "PSMain", pixelProfile.c_str(), &transparentBackfaceDistancePS },
            { L"Raster/Transparency/TransparentOIT_PS.hlsl", "PSMain", pixelProfile.c_str(), &transparentOitPS },
            { L"Raster/Transparency/TransparentOITComposite_PS.hlsl", "PSMain", pixelProfile.c_str(), &transparentOitCompositePS },
            { L"Raster/Lighting/Shadow/ShadowDepth_VS.hlsl", "VSMain", vertexProfile.c_str(), &shadowDepthVS },
            { L"Raster/Lighting/Shadow/ShadowVSM_PS.hlsl", "PS_ShadowVSM", pixelProfile.c_str(), &shadowVsmPS },
            { L"Raster/Lighting/Shadow/ShadowAlphaMask_PS.hlsl", "PSMain", pixelProfile.c_str(), &shadowAlphaMaskPS },
            { L"Raster/Lighting/Shadow/ShadowVSM_GaussBlur_CS.hlsl", "CS_BlurH", computeProfile.c_str(), &shadowVsmBlurHCS },
            { L"Raster/Lighting/Shadow/ShadowVSM_GaussBlur_CS.hlsl", "CS_BlurV", computeProfile.c_str(), &shadowVsmBlurVCS },
            { L"Raster/Toon/ToonOutline_VS.hlsl", "VSMain", vertexProfile.c_str(), &toonOutlineVS },
            { L"Raster/Toon/ToonOutline_PS.hlsl", "PSMain", pixelProfile.c_str(), &toonOutlinePS },
            { L"Raster/Debug/Wireframe_VS.hlsl", "VSMain", vertexProfile.c_str(), &wireframeVS },
            { L"Raster/Debug/Wireframe_PS.hlsl", "PSMain", pixelProfile.c_str(), &wireframePS },
            { L"Raster/Geometry/Decal/DeferredDecal_VS.hlsl", "VSMain", vertexProfile.c_str(), &deferredDecalVS },
            { L"Raster/Geometry/Decal/DeferredDecal_PS.hlsl", "PSMain", pixelProfile.c_str(), &deferredDecalPS },
        });

        for (const ShaderSpec& spec : shaderSpecs) {
            if (!loadOrCompileShader(spec)) {
                return false;
            }
        }

        D3D12_INPUT_ELEMENT_DESC inputElementDescs[] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 0,  D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "NORMAL",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, 12, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 24, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32G32_FLOAT,       0, 40, D3D12_INPUT_CLASSIFICATION_PER_VERTEX_DATA, 0 }
        };

        auto blendDesc = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        // Opaque pass: disable blending to avoid translucency
        blendDesc.RenderTarget[0].BlendEnable = FALSE;
        blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        auto rast = CD3DX12_RASTERIZER_DESC(D3D12_DEFAULT);
        rast.CullMode = D3D12_CULL_MODE_NONE;

        auto shadowRast = MakeDirectionalShadowRasterizerDesc();

        // D16_UNORM bias dedicated to point/spot cube shadows. With reverse-Z the side where
        // D32_FLOAT's exponent scaling concentrates precision moves from z=1 to z=0, i.e. from
        // the near plane to the far plane; D16's DepthBias, being a fixed NDC step, still does
        // not shrink there the way D32_FLOAT's does. At close range with a 90-degree FOV, using
        // shadowRast's cascade-tuned values would let occluder depth overtake receiver depth,
        // making shadows disappear (peter-panning), so a separate (also re-tuned-pending) bias
        // is kept here.
        auto pointSpotShadowRast = rast;
        pointSpotShadowRast.DepthBias = -24;
        pointSpotShadowRast.DepthBiasClamp = 0.01f;
        pointSpotShadowRast.SlopeScaledDepthBias = -0.5f;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDesc = {};
        psoDesc.InputLayout = { inputElementDescs, _countof(inputElementDescs) };
        psoDesc.pRootSignature = GetRootSignature();
        psoDesc.VS = { vertexShader->GetBufferPointer(), vertexShader->GetBufferSize() };
        psoDesc.PS = { pixelShader->GetBufferPointer(), pixelShader->GetBufferSize() };
        psoDesc.RasterizerState = rast;
        psoDesc.BlendState = blendDesc;
        psoDesc.DepthStencilState = CD3DX12_DEPTH_STENCIL_DESC(D3D12_DEFAULT);
        psoDesc.DepthStencilState.DepthEnable = TRUE;
        // Reverse-Z: near=1.0, far=0.0, so a fragment passes when its depth is >= what's stored.
        psoDesc.DepthStencilState.DepthFunc = D3D12_COMPARISON_FUNC_GREATER_EQUAL;
        psoDesc.DepthStencilState.StencilEnable = FALSE;
        ApplyCommonPsoDefaults(psoDesc);
        psoDesc.NumRenderTargets = 5;
        psoDesc.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT; // SceneColor HDR
        psoDesc.RTVFormats[1] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; // GBufferAlbedo (PS writes linear; _SRGB view encodes on write/decodes on read to preserve dark precision in 8-bit)
        psoDesc.RTVFormats[2] = DXGI_FORMAT_R16G16B16A16_FLOAT; // GBufferNormal
        psoDesc.RTVFormats[3] = DXGI_FORMAT_R8G8B8A8_UNORM;    // GBufferMaterial
        psoDesc.RTVFormats[4] = DXGI_FORMAT_R16G16B16A16_FLOAT; // GBufferEmissive
        psoDesc.DSVFormat = DXGI_FORMAT_D32_FLOAT;

        auto drainD3D12InfoQueue = [&]()
        {
            DrainD3D12InfoQueue(device.GetDevice());
        };

        auto createPipelineState = [&](const char* label,
                                       const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc,
                                       PipelineState& outState) -> bool
        {
            hr = device.CreateGraphicsPipelineState(desc, outState);
            if (FAILED(hr)) {
                std::string context = "RenderPipelineStateCache::Initialize: CreateGraphicsPipelineState(";
                context += label;
                context += ")";
                LogFail(context.c_str(), hr);
                drainD3D12InfoQueue();
                return false;
            }

            return true;
        };

        // psoDesc is not built into a PSO of its own: command lists reset with no initial PSO and every
        // pass binds its own. It stays as the base the decal / OIT / skinned descs copy.

        // Vertex-path GBuffer pipelines, built through IRhiDevice (todo083 phase 1) on the GBuffer-fill
        // layout: the mesh Vertex in, cull none, GREATER_EQUAL depth with writes (reverse-Z), no blend,
        // the five GBuffer targets (albedo sRGB, normal, material, emissive, specular workflow) and D32.
        // The device owns them; the members hold the encoder-bindable handles. gbufferDesc stays in
        // scope as the base of the skinned GBuffer pipeline (InitializeSkinnedPipelines).
        RhiShaderModuleDesc gbufferShaders[2]{};
        gbufferShaders[0].bytecode = vertexShader->GetBufferPointer();
        gbufferShaders[0].bytecodeSize = vertexShader->GetBufferSize();
        gbufferShaders[0].entryPoint = "VSMain";
        gbufferShaders[0].stage = RhiShaderStageFlags::Vertex;
        gbufferShaders[1].bytecode = gbufferPixelShader->GetBufferPointer();
        gbufferShaders[1].bytecodeSize = gbufferPixelShader->GetBufferSize();
        gbufferShaders[1].entryPoint = "PSMain";
        gbufferShaders[1].stage = RhiShaderStageFlags::Pixel;
        RhiVertexAttributeDesc gbufferAttributes[4]{};
        gbufferAttributes[0] = { "POSITION", 0, RhiFormat::R32G32B32Float, 0, offsetof(Vertex, position) };
        gbufferAttributes[1] = { "NORMAL", 0, RhiFormat::R32G32B32Float, 0, offsetof(Vertex, normal) };
        gbufferAttributes[2] = { "COLOR", 0, RhiFormat::R32G32B32A32Float, 0, offsetof(Vertex, color) };
        gbufferAttributes[3] = { "TEXCOORD", 0, RhiFormat::R32G32Float, 0, offsetof(Vertex, uv) };
        RhiVertexBindingDesc gbufferBinding{};
        gbufferBinding.stride = sizeof(Vertex);
        const RhiFormat gbufferFormats[5] = {
            RhiFormat::R8G8B8A8UNormSrgb,  // GBufferAlbedo (PS writes linear; the sRGB view encodes on write)
            RhiFormat::R16G16B16A16Float,  // GBufferNormal
            RhiFormat::R8G8B8A8UNorm,      // GBufferMaterial
            RhiFormat::R16G16B16A16Float,  // GBufferEmissive
            RhiFormat::R8G8B8A8UNorm,      // GBufferSpecularWorkflow
        };

        RhiGraphicsPipelineDesc gbufferDesc{};
        gbufferDesc.layout = gbufferLayout;
        gbufferDesc.shaders = gbufferShaders;
        gbufferDesc.shaderCount = 2;
        gbufferDesc.vertexAttributes = gbufferAttributes;
        gbufferDesc.vertexAttributeCount = 4;
        gbufferDesc.vertexBindings = &gbufferBinding;
        gbufferDesc.vertexBindingCount = 1;
        gbufferDesc.raster.cullMode = RhiCullMode::None;
        gbufferDesc.depthStencil.depthCompare = RhiCompareOp::GreaterEqual;
        gbufferDesc.colorFormats = gbufferFormats;
        gbufferDesc.colorFormatCount = 5;
        gbufferDesc.depthStencilFormat = RhiFormat::D32Float;
        {
            // Back / front variants for `render.cull`: optional, a failed one stays invalid and
            // SelectCull falls back to the cull-none base.
            if (!CreateBindablePipeline(device, "OpaqueGBuffer", gbufferDesc, m_gbufferPipeline)) { return false; }
            CreateBindableCullVariants(device, "OpaqueGBuffer", gbufferDesc, m_gbufferCullVariants);

            // `render.prepass 1`: a depth-only pass with the SAME vertex shader (no PS, no colour
            // writes), then the GBuffer with depth EQUAL and no depth writes, so each pixel runs the
            // GBuffer PS once. The identical VS bytecode keeps both passes' depth bit-equal (UE's
            // "DepthPass + EarlyZPassOnlyMaterialMasking off" setup; Wihlidal 2016 / AMD GPUOpen notes).
            // Optional: creation failures leave the handles invalid and the prepass off. The prepass
            // keeps the five target formats so it runs inside the same GBuffer render pass.
            RhiGraphicsPipelineDesc prepassDesc = gbufferDesc;
            prepassDesc.shaderCount = 1;
            prepassDesc.blend.colorWriteEnabled = false;
            if (CreateBindablePipeline(device, "OpaqueGBufferPrepass", prepassDesc, m_gbufferPrepassPipeline)) {
                CreateBindableCullVariants(device, "OpaqueGBufferPrepass", prepassDesc, m_gbufferPrepassCullVariants);
            }
            RhiGraphicsPipelineDesc equalDesc = gbufferDesc;
            equalDesc.depthStencil.depthCompare = RhiCompareOp::Equal;
            equalDesc.depthStencil.depthWriteEnabled = false;
            if (CreateBindablePipeline(device, "OpaqueGBufferEqual", equalDesc, m_gbufferEqualPipeline)) {
                CreateBindableCullVariants(device, "OpaqueGBufferEqual", equalDesc, m_gbufferEqualCullVariants);
            }
        }

        // Toon outline, editor wireframe and transparent backface distance pipelines, built through
        // IRhiDevice (todo083 phase 1) on the main layout. All read the mesh Vertex (POSITION / NORMAL /
        // COLOR / TEXCOORD, offsets from Meshes::Vertex) and draw one colour target against the D32 scene
        // depth with GREATER_EQUAL (reverse-Z), no blend. The device owns them; the members hold the
        // encoder-bindable handles.
        {
            RhiVertexAttributeDesc meshAttributes[5]{};
            meshAttributes[0] = { "POSITION", 0, RhiFormat::R32G32B32Float, 0, offsetof(Vertex, position) };
            meshAttributes[1] = { "NORMAL", 0, RhiFormat::R32G32B32Float, 0, offsetof(Vertex, normal) };
            meshAttributes[2] = { "COLOR", 0, RhiFormat::R32G32B32A32Float, 0, offsetof(Vertex, color) };
            meshAttributes[3] = { "TEXCOORD", 0, RhiFormat::R32G32Float, 0, offsetof(Vertex, uv) };
            // Stream 1 = smoothed outline normals (MeshBuffer::BindOutlineStream), toon outline only.
            meshAttributes[4] = { "OUTLINENORMAL", 0, RhiFormat::R32G32B32Float, 1, 0 };
            RhiVertexBindingDesc meshBindings[2]{};
            meshBindings[0].binding = 0;
            meshBindings[0].stride = sizeof(Vertex);
            meshBindings[1].binding = 1;
            meshBindings[1].stride = sizeof(float) * 3u;
            auto createMeshOverlayPso = [&](const char* label, const ComPtr<ID3DBlob>& vs, const ComPtr<ID3DBlob>& ps,
                                            uint32_t streamCount, const RhiRasterStateDesc& raster,
                                            bool depthWrite, RhiFormat colorFormat,
                                            RhiPipelineHandle& outBindable) -> bool {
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
                desc.layout = mainLayout;
                desc.shaders = shaders;
                desc.shaderCount = 2;
                desc.vertexAttributes = meshAttributes;
                desc.vertexAttributeCount = streamCount == 2 ? 5u : 4u;
                desc.vertexBindings = meshBindings;
                desc.vertexBindingCount = streamCount;
                desc.raster = raster;
                desc.depthStencil.depthWriteEnabled = depthWrite;
                desc.depthStencil.depthCompare = RhiCompareOp::GreaterEqual;
                desc.colorFormats = &colorFormat;
                desc.colorFormatCount = 1;
                desc.depthStencilFormat = RhiFormat::D32Float;
                const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(desc);
                outBindable = pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
                if (!outBindable.IsValid()) {
                    std::string msg = "RenderPipelineStateCache::Initialize: ";
                    msg += label;
                    msg += " CreateRhiGraphicsPipeline failed\n";
                    DebugLog(msg.c_str());
                    return false;
                }
                return true;
            };

            // Toon outline pass (inverted-hull technique): only front faces are culled so the back
            // faces -- pushed outward along the normal in the VS -- remain and draw as a silhouette rim
            // around the model. Writes depth like the opaque pass so the rim is properly occluded by
            // nearer geometry.
            RhiRasterStateDesc toonOutlineRaster{};
            toonOutlineRaster.cullMode = RhiCullMode::Front;
            if (!createMeshOverlayPso("ToonOutline", toonOutlineVS, toonOutlinePS, 2, toonOutlineRaster, true,
                                      RhiFormat::R16G16B16A16Float, m_toonOutlinePipeline)) { return false; }

            // Editor wireframe overlay (view mode "Wireframe"): wireframe fill, cull none. It tests
            // against the scene depth without writing it; the positive bias pulls the lines toward the
            // camera in reverse-Z (GREATER_EQUAL), so edges of the visible surface win against the
            // surface they were rasterized from.
            RhiRasterStateDesc wireframeRaster{};
            wireframeRaster.fillMode = RhiFillMode::Wireframe;
            wireframeRaster.cullMode = RhiCullMode::None;
            wireframeRaster.depthBias = 64;
            wireframeRaster.depthBiasClamp = 0.0f;
            wireframeRaster.slopeScaledDepthBias = 1.0f;
            if (!createMeshOverlayPso("Wireframe", wireframeVS, wireframePS, 1, wireframeRaster, false,
                                      RhiFormat::R16G16B16A16Float, m_wireframePipeline)) { return false; }

            // Transparent backface distance (TransparentBackfaceDistanceRenderPass): back faces only,
            // depth tested without writes, R32_FLOAT distance target read by the transparent lighting.
            RhiRasterStateDesc backfaceDistanceRaster{};
            backfaceDistanceRaster.cullMode = RhiCullMode::Front;
            if (!createMeshOverlayPso("TransparentBackfaceDistance", vertexShader, transparentBackfaceDistancePS, 1,
                                      backfaceDistanceRaster, false, RhiFormat::R32Float,
                                      m_transparentBackfaceDistancePipeline)) { return false; }
        }

        // Deferred decal (DeferredDecalRenderPass): the decal box from SV_VertexID, back faces only and no depth
        // test so it still covers its pixels with the camera inside the box. Blends over albedo (rgb), normal
        // (rgb; w keeps the camera distance) and material (roughness, metallic) with the PS's alpha.
        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoDeferredDecal = psoDesc;
        psoDeferredDecal.InputLayout = { nullptr, 0 };
        psoDeferredDecal.VS = { deferredDecalVS->GetBufferPointer(), deferredDecalVS->GetBufferSize() };
        psoDeferredDecal.PS = { deferredDecalPS->GetBufferPointer(), deferredDecalPS->GetBufferSize() };
        auto decalRast = rast;
        decalRast.CullMode = D3D12_CULL_MODE_FRONT;
        psoDeferredDecal.RasterizerState = decalRast;
        psoDeferredDecal.DepthStencilState.DepthEnable = FALSE;
        psoDeferredDecal.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        psoDeferredDecal.DSVFormat = DXGI_FORMAT_UNKNOWN;
        psoDeferredDecal.BlendState = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        psoDeferredDecal.BlendState.IndependentBlendEnable = TRUE;
        const UINT8 decalWriteMasks[3] = {
            D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE,
            D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN | D3D12_COLOR_WRITE_ENABLE_BLUE,
            D3D12_COLOR_WRITE_ENABLE_RED | D3D12_COLOR_WRITE_ENABLE_GREEN,
        };
        for (UINT rtIndex = 0; rtIndex < 3; ++rtIndex) {
            D3D12_RENDER_TARGET_BLEND_DESC& rt = psoDeferredDecal.BlendState.RenderTarget[rtIndex];
            rt.BlendEnable = TRUE;
            rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt.BlendOp = D3D12_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D12_BLEND_ZERO;
            rt.DestBlendAlpha = D3D12_BLEND_ONE;
            rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            rt.RenderTargetWriteMask = decalWriteMasks[rtIndex];
        }
        psoDeferredDecal.NumRenderTargets = 3;
        psoDeferredDecal.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB; // GBufferAlbedo
        psoDeferredDecal.RTVFormats[1] = DXGI_FORMAT_R16G16B16A16_FLOAT; // GBufferNormal
        psoDeferredDecal.RTVFormats[2] = DXGI_FORMAT_R8G8B8A8_UNORM;     // GBufferMaterial
        for (UINT rtIndex = 3; rtIndex < _countof(psoDeferredDecal.RTVFormats); ++rtIndex) {
            psoDeferredDecal.RTVFormats[rtIndex] = DXGI_FORMAT_UNKNOWN;
        }
        if (!createPipelineState("DeferredDecal", psoDeferredDecal, m_deferredDecalPipelineState)) { return false; }

        // DeferredLighting / GBufferDebug layout and pipelines, built through IRhiDevice (todo083 phase 1).
        // The device owns the objects; the members hold the encoder-bindable handles. Same layout as the
        // hand-written D3D12 root signature it replaces (Flags NONE, every parameter PS only):
        // [0..13] t0-t5, t6-t7 (2), t8, t9, t11-t15 - one SRV table each
        // [14] b1, [15] b2 - root CBVs; [16] t10 - root SRV
        // [17] t16 - point light cube shadow map (Texture2DArray, 6 faces)
        // [18] t17-t18 - prefiltered environment cube + BRDF LUT for split-sum specular IBL;
        //      the irradiance cube stays at t8 (param 7)
        // [19] b3 - WaterCausticsCB (stage 4e-2), always bound (zeros = off)
        // [20] t19 - ocean ripple slopes, [21] t20 - ocean surface heights; root SRVs, read only
        //      while WaterCausticsCB says they are bound (WaterCaustics.hlsli)
        // [22] t21 - denoised directional contact shadow mask (ContactShadowRenderPass), read only
        //      while LightCB u_lightCounts.z says so; some Texture2D SRV is always bound
        // [23] t22 - RP-1 reflection probe prefilter cube (TextureCube, a null cube until captured)
        // [24] b4 - ReflectionProbeCB (PBR_ReflectionProbe.hlsli), always bound (boxMin.w = 0 means off)
        // [25] t23 - SWRT ReSTIR DI lighting (light index + 1, W * visibility; null SRV while off)
        // [26] t24 - SWRT ReSTIR GI indirect diffuse (irradiance / pi, M; null SRV while off)
        // [27] t25 - LTC area lights (root SRV, PBR_AreaLight.hlsli; read only while u_areaLightParams.x > 0)
        // [28] t26 - LTC GGX tables (root SRV, Libraries/ltc; same condition)
        // [29] t27 - IES profiles (root SRV, LightSystem::LoadIesProfile; read only for lights with an IES slot)
        // [30] t28 - lightmap L2 screen resolve (LightmapResolveRenderPass; read only while LightCB
        //      u_lightCounts.w has bit 128 or 256; some Texture2D SRV is always bound)
        // Static samplers: mainSamplers above (s0 8x anisotropic linear-wrap, s1 shadow comparison).
        {
            RhiBindingRangeDesc deferredBindings[31]{};
            auto table = [&](uint32_t index, uint32_t baseRegister, uint32_t count) {
                deferredBindings[index].type = RhiBindingType::ShaderResource;
                deferredBindings[index].baseRegister = baseRegister;
                deferredBindings[index].descriptorCount = count;
            };
            auto rootDescriptor = [&](uint32_t index, RhiBindingType type, uint32_t baseRegister) {
                deferredBindings[index].type = type;
                deferredBindings[index].baseRegister = baseRegister;
                deferredBindings[index].inlineRootDescriptor = true;
                deferredBindings[index].bufferResource = true;
            };
            const uint32_t tableRegisters[14] = {
                0,  // GBufferAlbedo
                1,  // GBufferNormal
                2,  // GBufferMaterial
                3,  // GBufferEmissive
                4,  // ShadowMap
                5,  // SceneDepth
                6,  // Point/spot light buffers, range t6-t7
                8,  // Irradiance cubemap
                9,  // Runtime AO
                11, // Reflection
                12, // Spot shadow map
                13, // VSM shadow array
                14, // Transparent backface distance
                15, // GBufferSpecularWorkflow
            };
            for (uint32_t i = 0; i < 14; ++i) {
                table(i, tableRegisters[i], i == 6 ? 2u : 1u);
            }
            rootDescriptor(14, RhiBindingType::ConstantBuffer, 1);
            rootDescriptor(15, RhiBindingType::ConstantBuffer, 2);
            rootDescriptor(16, RhiBindingType::ShaderResource, 10);
            table(17, 16, 1);
            table(18, 17, 2);
            rootDescriptor(19, RhiBindingType::ConstantBuffer, 3);
            rootDescriptor(20, RhiBindingType::ShaderResource, 19);
            rootDescriptor(21, RhiBindingType::ShaderResource, 20);
            table(22, 21, 1);
            table(23, 22, 1);
            rootDescriptor(24, RhiBindingType::ConstantBuffer, 4);
            table(25, 23, 1);
            table(26, 24, 1);
            rootDescriptor(27, RhiBindingType::ShaderResource, 25);
            rootDescriptor(28, RhiBindingType::ShaderResource, 26);
            rootDescriptor(29, RhiBindingType::ShaderResource, 27);
            table(30, 28, 1);
            for (RhiBindingRangeDesc& binding : deferredBindings) {
                binding.visibility = RhiShaderStageFlags::Pixel;
            }

            RhiPipelineLayoutDesc deferredLayoutDesc{};
            deferredLayoutDesc.bindings = deferredBindings;
            deferredLayoutDesc.bindingCount = 31;
            deferredLayoutDesc.staticSamplers = mainSamplers;
            deferredLayoutDesc.staticSamplerCount = 2;
            deferredLayoutDesc.allowInputAssembler = false;
            const RhiPipelineLayoutHandle deferredLayout = device.CreateRhiPipelineLayout(deferredLayoutDesc);
            m_deferredLightingLayout =
                deferredLayout.IsValid() ? device.GetBindablePipelineLayoutHandle(deferredLayout) : RhiPipelineLayoutHandle{};
            if (!m_deferredLightingLayout.IsValid()) {
                DebugLog("RenderPipelineStateCache::Initialize: DeferredLighting CreateRhiPipelineLayout failed\n");
                return false;
            }

            // Fullscreen triangle from SV_VertexID into SceneColor: no input layout, cull none, depth off, no blend.
            // The subsurface variant also writes the split diffuse to "SubsurfaceDiffuse" (RGBA16F, target 1).
            auto createDeferredPso = [&](const char* label, const ComPtr<ID3DBlob>& ps, const char* entryPoint,
                                         uint32_t colorFormatCount, RhiPipelineHandle& outBindable) -> bool {
                RhiShaderModuleDesc shaders[2]{};
                shaders[0].bytecode = ssaoVS->GetBufferPointer();
                shaders[0].bytecodeSize = ssaoVS->GetBufferSize();
                shaders[0].entryPoint = "VSMain";
                shaders[0].stage = RhiShaderStageFlags::Vertex;
                shaders[1].bytecode = ps->GetBufferPointer();
                shaders[1].bytecodeSize = ps->GetBufferSize();
                shaders[1].entryPoint = entryPoint;
                shaders[1].stage = RhiShaderStageFlags::Pixel;

                const RhiFormat colorFormats[2] = { RhiFormat::R16G16B16A16Float, RhiFormat::R16G16B16A16Float };
                RhiGraphicsPipelineDesc desc{};
                desc.layout = deferredLayout;
                desc.shaders = shaders;
                desc.shaderCount = 2;
                desc.raster.cullMode = RhiCullMode::None;
                desc.depthStencil.depthTestEnabled = false;
                desc.depthStencil.depthWriteEnabled = false;
                desc.colorFormats = colorFormats;
                desc.colorFormatCount = colorFormatCount;
                const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(desc);
                outBindable = pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
                if (!outBindable.IsValid()) {
                    std::string msg = "RenderPipelineStateCache::Initialize: ";
                    msg += label;
                    msg += " CreateRhiGraphicsPipeline failed\n";
                    DebugLog(msg.c_str());
                    return false;
                }
                return true;
            };
            if (!createDeferredPso("DeferredLighting", deferredLightingPixelShader, "PSMain", 1, m_deferredLightingPipeline)) { return false; }
            if (!createDeferredPso("DeferredLightingSubsurface", deferredLightingSubsurfacePixelShader, "PSMainSubsurface", 2,
                                   m_deferredLightingSubsurfacePipeline)) { return false; }
            if (!createDeferredPso("GBufferDebug", gbufferDebugPixelShader, "PSMain", 1, m_gbufferDebugPipeline)) { return false; }
        }

        D3D12_BLEND_DESC transparentBlend = blendDesc;
        for (UINT rtIndex = 0; rtIndex < 5; ++rtIndex) {
            auto& rt = transparentBlend.RenderTarget[rtIndex];
            rt.BlendEnable = (rtIndex == 0) ? TRUE : FALSE;
            rt.SrcBlend = D3D12_BLEND_SRC_ALPHA;
            rt.DestBlend = D3D12_BLEND_INV_SRC_ALPHA;
            rt.BlendOp = D3D12_BLEND_OP_ADD;
            rt.SrcBlendAlpha = D3D12_BLEND_ONE;
            rt.DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
            rt.BlendOpAlpha = D3D12_BLEND_OP_ADD;
            rt.RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        }

        D3D12_BLEND_DESC oitBlend = CD3DX12_BLEND_DESC(D3D12_DEFAULT);
        oitBlend.IndependentBlendEnable = TRUE;
        oitBlend.RenderTarget[0].BlendEnable = TRUE;
        oitBlend.RenderTarget[0].SrcBlend = D3D12_BLEND_ONE;
        oitBlend.RenderTarget[0].DestBlend = D3D12_BLEND_ONE;
        oitBlend.RenderTarget[0].BlendOp = D3D12_BLEND_OP_ADD;
        oitBlend.RenderTarget[0].SrcBlendAlpha = D3D12_BLEND_ONE;
        oitBlend.RenderTarget[0].DestBlendAlpha = D3D12_BLEND_ONE;
        oitBlend.RenderTarget[0].BlendOpAlpha = D3D12_BLEND_OP_ADD;
        oitBlend.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        oitBlend.RenderTarget[1].BlendEnable = TRUE;
        oitBlend.RenderTarget[1].SrcBlend = D3D12_BLEND_ZERO;
        oitBlend.RenderTarget[1].DestBlend = D3D12_BLEND_INV_SRC_COLOR;
        oitBlend.RenderTarget[1].BlendOp = D3D12_BLEND_OP_ADD;
        oitBlend.RenderTarget[1].SrcBlendAlpha = D3D12_BLEND_ZERO;
        oitBlend.RenderTarget[1].DestBlendAlpha = D3D12_BLEND_INV_SRC_ALPHA;
        oitBlend.RenderTarget[1].BlendOpAlpha = D3D12_BLEND_OP_ADD;
        oitBlend.RenderTarget[1].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC psoTransparentOit = psoDesc;
        psoTransparentOit.DepthStencilState.DepthWriteMask = D3D12_DEPTH_WRITE_MASK_ZERO;
        psoTransparentOit.PS = { transparentOitPS->GetBufferPointer(), transparentOitPS->GetBufferSize() };
        psoTransparentOit.BlendState = oitBlend;
        psoTransparentOit.NumRenderTargets = 2;
        psoTransparentOit.RTVFormats[0] = DXGI_FORMAT_R16G16B16A16_FLOAT;
        psoTransparentOit.RTVFormats[1] = DXGI_FORMAT_R16_FLOAT;
        psoTransparentOit.RTVFormats[2] = DXGI_FORMAT_UNKNOWN;
        psoTransparentOit.RTVFormats[3] = DXGI_FORMAT_UNKNOWN;
        psoTransparentOit.RTVFormats[4] = DXGI_FORMAT_UNKNOWN;
        if (!createPipelineState("CookTorranceGGXTransparentOIT", psoTransparentOit, m_transparentOitPipelineState)) { return false; }

        // Fullscreen post-process / composite PSOs on the main layout, created through IRhiDevice: the
        // SSAO VS draws a triangle from SV_VertexID (no input layout), cull none, depth off. The device
        // owns them; createPostPipeline returns the encoder-bindable handle, createPostPso hands it on
        // as a borrowed pointer for the raw D3D12 command-list passes.
        enum class PostBlend { Replace, AddKeepAlpha, AddReplaceAlpha };
        auto createPostPipeline = [&](const char* label, const ComPtr<ID3DBlob>& vs, const ComPtr<ID3DBlob>& ps,
                                      RhiFormat format, PostBlend blendMode,
                                      const RhiVertexAttributeDesc* attributes = nullptr,
                                      const RhiVertexBindingDesc* binding = nullptr) -> RhiPipelineHandle {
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
            desc.layout = mainLayout;
            desc.shaders = shaders;
            desc.shaderCount = 2;
            if (attributes) {
                desc.vertexAttributes = attributes;
                desc.vertexAttributeCount = 1;
                desc.vertexBindings = binding;
                desc.vertexBindingCount = 1;
            }
            desc.raster.cullMode = RhiCullMode::None;
            desc.depthStencil.depthTestEnabled = false;
            desc.depthStencil.depthWriteEnabled = false;
            if (blendMode != PostBlend::Replace) {
                desc.blend.alphaBlendEnabled = true;
                desc.blend.additive = true;
                desc.blend.alphaMode =
                    blendMode == PostBlend::AddKeepAlpha ? RhiBlendAlphaMode::KeepDest : RhiBlendAlphaMode::Source;
            }
            desc.colorFormats = &format;
            desc.colorFormatCount = 1;
            const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(desc);
            const RhiPipelineHandle bindable =
                pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
            if (!bindable.IsValid()) {
                std::string msg = "RenderPipelineStateCache::Initialize: ";
                msg += label;
                msg += " CreateRhiGraphicsPipeline failed\n";
                DebugLog(msg.c_str());
            }
            return bindable;
        };
        auto createPostPso = [&](const char* label, const ComPtr<ID3DBlob>& vs, const ComPtr<ID3DBlob>& ps,
                                 RhiFormat format, PostBlend blendMode, ID3D12PipelineState*& outBorrowed,
                                 const RhiVertexAttributeDesc* attributes = nullptr,
                                 const RhiVertexBindingDesc* binding = nullptr) -> bool {
            const RhiPipelineHandle bindable = createPostPipeline(label, vs, ps, format, blendMode, attributes, binding);
            if (!bindable.IsValid()) {
                return false;
            }
            outBorrowed = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
            return true;
        };

        // Weighted blended OIT resolve (TransparentCompositeRenderPass): replaces SceneColor with the
        // transmission copy blended under the accumulated transparent colour.
        m_transparentOitCompositePipeline = createPostPipeline("TransparentOITComposite", ssaoVS, transparentOitCompositePS,
                                                               RhiFormat::R16G16B16A16Float, PostBlend::Replace);
        if (!m_transparentOitCompositePipeline.IsValid()) { return false; }
        const RhiFormat sdrFormat = RhiFormat::R8G8B8A8UNorm;
        // HDR10 variants: same shader and state, only the target differs (R10G10B10A2 matches the swap
        // chain's back buffer when Renderer::m_hdrOutputActive is true, see Dx12GraphicsDeviceInit.cpp /
        // Renderer::ResizeViewport). A graphics PSO's declared RTV formats must exactly match the RTV
        // actually bound at Draw, so the SDR PSO cannot be reused for the HDR10 back buffer.
        const RhiFormat hdr10Format = RhiFormat::R10G10B10A2UNorm;

        // FinalLit uses this pass as an additive specular-indirect contribution:
        // SceneColor.rgb = raster.rgb + SWRTComposite.rgb; SceneColor.a is kept (ZERO / ONE).
        if (!createPostPso("SWRTReflectionComposite", ssaoVS, swrtReflectionCompositePS, RhiFormat::R16G16B16A16Float,
                           PostBlend::AddKeepAlpha, m_swrtReflectionCompositePipelineState)) { return false; }

        if (!createPostPso("ToneMap", ssaoVS, toneMapPS, sdrFormat, PostBlend::Replace, m_toneMapPipelineState)) { return false; }
        if (!createPostPso("ToneMapHdr10", ssaoVS, toneMapPS, hdr10Format, PostBlend::Replace, m_toneMapHdr10PipelineState)) { return false; }

        // Bloom mip chain (BloomRenderer): scene-linear R16G16B16A16_FLOAT targets. The downsample
        // replaces what it covers; the upsample adds the blurred smaller mip onto the larger one
        // (ONE/ONE), so each level accumulates every coarser level (Jimenez 2014).
        if (!createPostPso("BloomDownsample", ssaoVS, bloomDownsamplePS, RhiFormat::R16G16B16A16Float,
                           PostBlend::Replace, m_bloomDownsamplePipelineState)) { return false; }
        if (!createPostPso("BloomUpsample", ssaoVS, bloomUpsamplePS, RhiFormat::R16G16B16A16Float,
                           PostBlend::AddReplaceAlpha, m_bloomUpsamplePipelineState)) { return false; }

        // Auto exposure meter (AutoExposure): writes (sum log L, count) per tile into a small
        // R32G32_FLOAT grid that the CPU reads back. No blending.
        if (!createPostPso("AutoExposureMeter", ssaoVS, autoExposureMeterPS, RhiFormat::R32G32Float,
                           PostBlend::Replace, m_autoExposureMeterPipelineState)) { return false; }

        if (!createPostPso("Fxaa", ssaoVS, fxaaPS, sdrFormat, PostBlend::Replace, m_fxaaPipelineState)) { return false; }
        if (!createPostPso("FxaaHdr10", ssaoVS, fxaaPS, hdr10Format, PostBlend::Replace, m_fxaaHdr10PipelineState)) { return false; }

        // W1 watercolor: same fullscreen replace as FXAA (SDR back buffer only).
        if (!createPostPso("Watercolor", ssaoVS, watercolorPS, sdrFormat, PostBlend::Replace, m_watercolorPipelineState)) { return false; }
        // Depth split view: replace right of the divider (scissored), SDR back buffer only.
        if (!createPostPso("DepthSplit", ssaoVS, depthSplitPS, sdrFormat, PostBlend::Replace, m_depthSplitPipelineState)) { return false; }

        // Temporal upscaling camera motion vectors (MotionVectorRenderPass), render-size RGBA16F target.
        if (!createPostPso("MotionVectors", ssaoVS, motionVectorPS, RhiFormat::R16G16B16A16Float, PostBlend::Replace, m_motionVectorPipelineState)) { return false; }

        // God rays are additive: the pass outputs only the scattered contribution, so the
        // tone-mapped image underneath has to survive the blend (ONE/ONE), unlike every other
        // fullscreen pass here which replaces what it covers.
        if (!createPostPso("LightShaft", ssaoVS, lightShaftPS, sdrFormat, PostBlend::AddReplaceAlpha, m_lightShaftPipelineState)) { return false; }
        if (!createPostPso("LightShaftHdr10", ssaoVS, lightShaftPS, hdr10Format, PostBlend::AddReplaceAlpha, m_lightShaftHdr10PipelineState)) { return false; }

        // Same additive blend as the shafts: the flare is light added to the image, not a
        // replacement for it.
        if (!createPostPso("LensFlare", ssaoVS, lensFlarePS, sdrFormat, PostBlend::AddReplaceAlpha, m_lensFlarePipelineState)) { return false; }
        if (!createPostPso("LensFlareHdr10", ssaoVS, lensFlarePS, hdr10Format, PostBlend::AddReplaceAlpha, m_lensFlareHdr10PipelineState)) { return false; }

        // Ray-traced mode is a mesh draw, not a fullscreen pass: the distorted grid that arrives at
        // the sensor IS the ghost, so the vertices have to be traced individually and the triangles
        // between them interpolated. One instance per surface pair. Grid vertex = float2 (LensFlareRenderPass).
        RhiVertexAttributeDesc lensFlareGridAttribute{};
        lensFlareGridAttribute.semantic = "POSITION";
        lensFlareGridAttribute.format = RhiFormat::R32G32Float;
        RhiVertexBindingDesc lensFlareGridBinding{};
        lensFlareGridBinding.stride = sizeof(float) * 2u;
        if (!createPostPso("LensFlareRayTraced", lensFlareRtVS, lensFlareRtPS, sdrFormat, PostBlend::AddReplaceAlpha,
                           m_lensFlareRayTracedPipelineState, &lensFlareGridAttribute, &lensFlareGridBinding)) { return false; }
        if (!createPostPso("LensFlareRayTracedHdr10", lensFlareRtVS, lensFlareRtPS, hdr10Format, PostBlend::AddReplaceAlpha,
                           m_lensFlareRayTracedHdr10PipelineState, &lensFlareGridAttribute, &lensFlareGridBinding)) { return false; }

        // Shadow pipeline (depth-only, no PS).
        //
        // Uses a dedicated position-only VS rather than the G-Buffer vertex shader. The
        // shadow passes have no pixel shader, so every interpolant the G-Buffer VS writes
        // (worldN, uv, color, lightPos, worldPos -- 16 floats) was produced and discarded,
        // on ~6.6M triangles per frame. The input layout is narrowed to match: the vertex
        // buffer stride is unchanged, so the IA just fetches POSITION's 12 bytes out of the
        // 48-byte vertex instead of all of it.
        //
        // ShadowD16 and ShadowVSM below copy this state, so both inherit the
        // narrowed layout and VS. That is safe for VSM because ShadowVSM_PS reads nothing
        // but SV_POSITION.z. Depth compare is GREATER (reverse-Z: near=1.0, far=0.0).
        //
        // Shadow / ShadowD16 / ShadowVSM / ShadowAlphaMask(D16) are built through IRhiDevice
        // (todo083 phase 1). The device owns them; the members borrow the bindable D3D12 pointers.
        // The skinned shadow pipelines (InitializeSkinnedPipelines) take the same two raster states.
        auto toRhiRaster = [](const D3D12_RASTERIZER_DESC& rasterDesc) {
            RhiRasterStateDesc raster{};
            raster.cullMode = RhiCullMode::None;
            raster.depthClipEnabled = rasterDesc.DepthClipEnable != FALSE;
            raster.depthBias = rasterDesc.DepthBias;
            raster.depthBiasClamp = rasterDesc.DepthBiasClamp;
            raster.slopeScaledDepthBias = rasterDesc.SlopeScaledDepthBias;
            return raster;
        };
        const RhiRasterStateDesc shadowRaster = toRhiRaster(shadowRast);
        const RhiRasterStateDesc pointSpotShadowRaster = toRhiRaster(pointSpotShadowRast);
        {
            RhiShaderModuleDesc shaders[2]{};
            shaders[0].bytecode = shadowDepthVS->GetBufferPointer();
            shaders[0].bytecodeSize = shadowDepthVS->GetBufferSize();
            shaders[0].entryPoint = "VSMain";
            shaders[0].stage = RhiShaderStageFlags::Vertex;
            shaders[1].bytecode = shadowVsmPS->GetBufferPointer();
            shaders[1].bytecodeSize = shadowVsmPS->GetBufferSize();
            shaders[1].entryPoint = "PS_ShadowVSM";
            shaders[1].stage = RhiShaderStageFlags::Pixel;
            // POSITION only, out of the 48-byte Vertex (the stride matters to Vulkan; D3D12 takes it
            // from the vertex buffer view).
            RhiVertexAttributeDesc positionAttribute{};
            positionAttribute.semantic = "POSITION";
            positionAttribute.format = RhiFormat::R32G32B32Float;
            RhiVertexBindingDesc vertexBinding{};
            vertexBinding.stride = 48u;

            RhiGraphicsPipelineDesc shadowDesc{};
            shadowDesc.layout = mainLayout;
            shadowDesc.shaders = shaders;
            shadowDesc.shaderCount = 1;
            shadowDesc.vertexAttributes = &positionAttribute;
            shadowDesc.vertexAttributeCount = 1;
            shadowDesc.vertexBindings = &vertexBinding;
            shadowDesc.vertexBindingCount = 1;
            shadowDesc.raster = shadowRaster;
            shadowDesc.depthStencil.depthCompare = RhiCompareOp::Greater;
            shadowDesc.depthStencilFormat = RhiFormat::D32Float;

            // Back / front variants for `render.cull`: optional, a failed one leaves nullptr and
            // SelectCull falls back to the cull-none base.
            if (!CreateBorrowedPipeline(device,"Shadow", shadowDesc, m_shadowPipelineState)) { return false; }
            CreateBorrowedCullVariants(device,"Shadow", shadowDesc, m_shadowCullVariants);

            // D16_UNORM DSV版(スポット/ポイントライトの512x512シャドウマップ用)。
            // それ以外は Shadow と同一(DSVFormat の不一致は GPU-Based Validation の
            // "depth stencil format does not match" エラー、悪化するとTDRの一因になる)。
            RhiGraphicsPipelineDesc shadowD16Desc = shadowDesc;
            shadowD16Desc.depthStencilFormat = RhiFormat::D16UNorm;
            shadowD16Desc.raster = pointSpotShadowRaster;
            if (!CreateBorrowedPipeline(device,"ShadowD16", shadowD16Desc, m_shadowD16PipelineState)) { return false; }
            CreateBorrowedCullVariants(device,"ShadowD16", shadowD16Desc, m_shadowD16CullVariants);

            // VSM shadow pipeline: same VS, writes two layers of warped (depth, depth²) to an R16G16B16A16_UNORM RTV
            const RhiFormat vsmFormat = RhiFormat::R16G16B16A16UNorm;
            RhiGraphicsPipelineDesc shadowVsmDesc = shadowDesc;
            shadowVsmDesc.shaderCount = 2;
            shadowVsmDesc.colorFormats = &vsmFormat;
            shadowVsmDesc.colorFormatCount = 1;
            if (!CreateBorrowedPipeline(device,"ShadowVSM", shadowVsmDesc, m_shadowVsmPipelineState)) { return false; }

            // Alpha-tested shadow casters (glTF alphaMode MASK). The position-only ShadowDepth_VS has no
            // UV, so these reuse the full G-Buffer vertex layout and VS and add ShadowAlphaMask_PS.
            // Only MASK draw items bind them; everything else stays on the PS-less pipelines above.
            RhiShaderModuleDesc alphaMaskShaders[2]{};
            alphaMaskShaders[0].bytecode = vertexShader->GetBufferPointer();
            alphaMaskShaders[0].bytecodeSize = vertexShader->GetBufferSize();
            alphaMaskShaders[0].entryPoint = "VSMain";
            alphaMaskShaders[0].stage = RhiShaderStageFlags::Vertex;
            alphaMaskShaders[1].bytecode = shadowAlphaMaskPS->GetBufferPointer();
            alphaMaskShaders[1].bytecodeSize = shadowAlphaMaskPS->GetBufferSize();
            alphaMaskShaders[1].entryPoint = "PSMain";
            alphaMaskShaders[1].stage = RhiShaderStageFlags::Pixel;
            RhiVertexAttributeDesc alphaMaskAttributes[4]{};
            alphaMaskAttributes[0] = { "POSITION", 0, RhiFormat::R32G32B32Float, 0, offsetof(Vertex, position) };
            alphaMaskAttributes[1] = { "NORMAL", 0, RhiFormat::R32G32B32Float, 0, offsetof(Vertex, normal) };
            alphaMaskAttributes[2] = { "COLOR", 0, RhiFormat::R32G32B32A32Float, 0, offsetof(Vertex, color) };
            alphaMaskAttributes[3] = { "TEXCOORD", 0, RhiFormat::R32G32Float, 0, offsetof(Vertex, uv) };

            RhiGraphicsPipelineDesc shadowAlphaMaskDesc = shadowDesc;
            shadowAlphaMaskDesc.shaders = alphaMaskShaders;
            shadowAlphaMaskDesc.shaderCount = 2;
            shadowAlphaMaskDesc.vertexAttributes = alphaMaskAttributes;
            shadowAlphaMaskDesc.vertexAttributeCount = 4;
            if (!CreateBorrowedPipeline(device,"ShadowAlphaMask", shadowAlphaMaskDesc, m_shadowAlphaMaskPipelineState)) { return false; }

            RhiGraphicsPipelineDesc shadowAlphaMaskD16Desc = shadowAlphaMaskDesc;
            shadowAlphaMaskD16Desc.depthStencilFormat = RhiFormat::D16UNorm;
            shadowAlphaMaskD16Desc.raster = pointSpotShadowRaster;
            if (!CreateBorrowedPipeline(device,"ShadowAlphaMaskD16", shadowAlphaMaskD16Desc, m_shadowAlphaMaskD16PipelineState)) { return false; }
        }

        // VSM Gaussian blur compute layout and pipelines, built through IRhiDevice (todo083 phase 1).
        // The device owns the objects; the members borrow the bindable D3D12 pointers that
        // LightSystemShadow binds on its raw command list.
        // [0] b0 - 4 root constants (width, height, sliceIndex, pad)
        // [1] t0 - source SRV table
        // [2] u0 - destination UAV table
        {
            RhiBindingRangeDesc blurBindings[3]{};
            blurBindings[0].type = RhiBindingType::RootConstants;
            blurBindings[0].rootConstantCount = 4;
            blurBindings[1].type = RhiBindingType::ShaderResource;
            blurBindings[2].type = RhiBindingType::UnorderedAccess;

            RhiPipelineLayoutDesc blurLayoutDesc{};
            blurLayoutDesc.bindings = blurBindings;
            blurLayoutDesc.bindingCount = 3;
            blurLayoutDesc.allowInputAssembler = false;
            const RhiPipelineLayoutHandle blurLayout = device.CreateRhiPipelineLayout(blurLayoutDesc);
            const RhiPipelineLayoutHandle bindableBlurLayout =
                blurLayout.IsValid() ? device.GetBindablePipelineLayoutHandle(blurLayout) : RhiPipelineLayoutHandle{};
            if (!bindableBlurLayout.IsValid()) {
                DebugLog("RenderPipelineStateCache::Initialize: VSM blur CreateRhiPipelineLayout failed\n");
                return false;
            }
            m_vsmBlurRootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableBlurLayout.id));

            auto createBlurPso = [&](const char* label, const ComPtr<ID3DBlob>& cs, const char* entry,
                                     ID3D12PipelineState*& outBorrowed) -> bool {
                RhiComputePipelineDesc desc{};
                desc.layout = blurLayout;
                desc.shader.bytecode = cs->GetBufferPointer();
                desc.shader.bytecodeSize = cs->GetBufferSize();
                desc.shader.entryPoint = entry;
                desc.shader.stage = RhiShaderStageFlags::Compute;
                const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
                const RhiPipelineHandle bindable =
                    pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
                if (!bindable.IsValid()) {
                    std::string msg = "RenderPipelineStateCache::Initialize: ";
                    msg += label;
                    msg += " CreateRhiComputePipeline failed\n";
                    DebugLog(msg.c_str());
                    return false;
                }
                outBorrowed = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
                return true;
            };
            if (!createBlurPso("VSM blur H", shadowVsmBlurHCS, "CS_BlurH", m_vsmBlurHPso)) return false;
            if (!createBlurPso("VSM blur V", shadowVsmBlurVCS, "CS_BlurV", m_vsmBlurVPso)) return false;
        }

        // Tessellation pipelines, built through IRhiDevice (todo083 phase 1): 3-control-point patches
        // of the mesh Vertex (same attributes as the GBuffer), cull none (the HS emits triangle_cw).
        // The GBuffer ones copy gbufferDesc and put VS+HS+DS+GS in front of the GBuffer PS; the
        // wireframe and patch-colour debug variants change only the fill mode / the DS and PS. The
        // shadow ones are VS+HS+DS depth-only with the vertex shadow pipelines' raster states and
        // GREATER (reverse-Z). The device owns them; the GBuffer members hold the encoder-bindable
        // handles, the shadow members borrow the D3D12 pointers LightSystemShadow binds. The forward
        // (SceneColor + GBuffer) tessellation PSO and its wireframe / debug copies had no callers and
        // are no longer built.
        {
            auto shaderModule = [](const ComPtr<ID3DBlob>& blob, const char* entry, RhiShaderStageFlags stage) {
                RhiShaderModuleDesc shader{};
                shader.bytecode = blob->GetBufferPointer();
                shader.bytecodeSize = blob->GetBufferSize();
                shader.entryPoint = entry;
                shader.stage = stage;
                return shader;
            };
            const RhiShaderModuleDesc tessShaders[5] = {
                shaderModule(tessVS, "VSMain", RhiShaderStageFlags::Vertex),
                shaderModule(tessHS, "HSMain", RhiShaderStageFlags::Hull),
                shaderModule(tessDS, "DSMain", RhiShaderStageFlags::Domain),
                shaderModule(tessGS, "GSMain", RhiShaderStageFlags::Geometry),
                shaderModule(gbufferPixelShader, "PSMain", RhiShaderStageFlags::Pixel),
            };
            RhiGraphicsPipelineDesc tessGBufferDesc = gbufferDesc;
            tessGBufferDesc.shaders = tessShaders;
            tessGBufferDesc.shaderCount = 5;
            tessGBufferDesc.topology = RhiPrimitiveTopology::PatchList;
            if (!CreateBindablePipeline(device, "TessellationGBuffer", tessGBufferDesc, m_tessGBufferPipeline)) { return false; }

            // Wireframe: lets the user see the polygons the tessellation stage forms.
            RhiGraphicsPipelineDesc tessWireframeDesc = tessGBufferDesc;
            tessWireframeDesc.raster.fillMode = RhiFillMode::Wireframe;
            if (!CreateBindablePipeline(device, "TessellationGBufferWireframe", tessWireframeDesc, m_tessGBufferWireframePipeline)) { return false; }

            // Patch colours: Tessellation_Debug_DS passes a per-patch colour that
            // Tessellation_Debug_GBuffer_PS writes as albedo, lit by the deferred Lighting pass.
            const RhiShaderModuleDesc tessDebugShaders[5] = {
                tessShaders[0],
                tessShaders[1],
                shaderModule(tessDebugDS, "DSMain", RhiShaderStageFlags::Domain),
                tessShaders[3],
                shaderModule(tessDebugGBufferPS, "PSMain", RhiShaderStageFlags::Pixel),
            };
            RhiGraphicsPipelineDesc tessDebugDesc = tessGBufferDesc;
            tessDebugDesc.shaders = tessDebugShaders;
            if (!CreateBindablePipeline(device, "TessellationGBufferDebug", tessDebugDesc, m_tessGBufferDebugPipeline)) { return false; }

            RhiGraphicsPipelineDesc tessShadowDesc{};
            tessShadowDesc.layout = mainLayout;
            tessShadowDesc.shaders = tessShaders;
            tessShadowDesc.shaderCount = 3;
            tessShadowDesc.vertexAttributes = gbufferAttributes;
            tessShadowDesc.vertexAttributeCount = 4;
            tessShadowDesc.vertexBindings = &gbufferBinding;
            tessShadowDesc.vertexBindingCount = 1;
            tessShadowDesc.topology = RhiPrimitiveTopology::PatchList;
            tessShadowDesc.raster = shadowRaster;
            tessShadowDesc.depthStencil.depthCompare = RhiCompareOp::Greater;
            tessShadowDesc.depthStencilFormat = RhiFormat::D32Float;
            if (!CreateBorrowedPipeline(device, "TessellationShadow", tessShadowDesc, m_tessShadowPipelineState)) { return false; }

            // D16_UNORM DSV版(スポット/ポイントライトの512x512シャドウマップ用、テッセレーションパス有効時)。
            RhiGraphicsPipelineDesc tessShadowD16Desc = tessShadowDesc;
            tessShadowD16Desc.depthStencilFormat = RhiFormat::D16UNorm;
            tessShadowD16Desc.raster = pointSpotShadowRaster;
            if (!CreateBorrowedPipeline(device, "TessellationShadowD16", tessShadowD16Desc, m_tessShadowD16PipelineState)) { return false; }
        }

        // Skybox (cube map, HDR / LDR) and procedural sky pipelines, built through IRhiDevice (todo083
        // phase 1): the same cube mesh (POSITION only, 12-byte SkyboxVertex) and depth state, only the
        // PS differs (the procedural one samples no texture). Depth test GREATER_EQUAL (reverse-Z)
        // without writes, cull none, no blend, into SceneColor. The device owns them; the members hold
        // the encoder-bindable handles.
        {
            RhiVertexAttributeDesc skyPositionAttribute{};
            skyPositionAttribute.semantic = "POSITION";
            skyPositionAttribute.format = RhiFormat::R32G32B32Float;
            RhiVertexBindingDesc skyVertexBinding{};
            skyVertexBinding.stride = sizeof(float) * 3u;
            const RhiFormat sceneColorFormat = RhiFormat::R16G16B16A16Float;

            auto createSkyPso = [&](const char* label, const ComPtr<ID3DBlob>& ps, RhiPipelineHandle& outBindable) -> bool {
                RhiShaderModuleDesc shaders[2]{};
                shaders[0].bytecode = skyboxVS->GetBufferPointer();
                shaders[0].bytecodeSize = skyboxVS->GetBufferSize();
                shaders[0].entryPoint = "VSMain";
                shaders[0].stage = RhiShaderStageFlags::Vertex;
                shaders[1].bytecode = ps->GetBufferPointer();
                shaders[1].bytecodeSize = ps->GetBufferSize();
                shaders[1].entryPoint = "PSMain";
                shaders[1].stage = RhiShaderStageFlags::Pixel;

                RhiGraphicsPipelineDesc desc{};
                desc.layout = mainLayout;
                desc.shaders = shaders;
                desc.shaderCount = 2;
                desc.vertexAttributes = &skyPositionAttribute;
                desc.vertexAttributeCount = 1;
                desc.vertexBindings = &skyVertexBinding;
                desc.vertexBindingCount = 1;
                desc.raster.cullMode = RhiCullMode::None;
                desc.depthStencil.depthWriteEnabled = false;
                desc.depthStencil.depthCompare = RhiCompareOp::GreaterEqual;
                desc.colorFormats = &sceneColorFormat;
                desc.colorFormatCount = 1;
                desc.depthStencilFormat = RhiFormat::D32Float;
                const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(desc);
                outBindable = pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
                if (!outBindable.IsValid()) {
                    std::string msg = "RenderPipelineStateCache::Initialize: ";
                    msg += label;
                    msg += " CreateRhiGraphicsPipeline failed\n";
                    DebugLog(msg.c_str());
                    return false;
                }
                return true;
            };
            if (!createSkyPso("SkyboxHDR", skyboxHdrPS, m_skyboxHdrPipeline)) { return false; }
            if (!createSkyPso("SkyboxLDR", skyboxLdrPS, m_skyboxLdrPipeline)) { return false; }
            if (!createSkyPso("ProceduralSky", proceduralSkyPS, m_proceduralSkyPipeline)) { return false; }
        }

        // RayMarch, VolumetricCloud ↁEInitializeEffectPipelines
        if (!InitializeEffectPipelines(device, vertexProfile, pixelProfile)) { return false; }

        // SSAO + SSAO Blur ↁEInitializeSsaoPipelines
        if (!InitializeSsaoPipelines(device, vertexProfile, pixelProfile)) { return false; }
        if (!InitializeContactShadowPipelines(device, vertexProfile, pixelProfile)) { return false; }
        if (!InitializeSubsurfacePipelines(device, vertexProfile, pixelProfile)) { return false; }
        if (!InitializeVolumetricFogPipeline(device, vertexProfile, pixelProfile)) { return false; }
        if (!InitializeScreenSpaceReflectionPipeline(device, computeProfile)) { return false; }
        // Mesh shader pipeline  Eoptional, requires D3D12 Mesh Shader Tier 1
        InitializeMeshShaderPipeline(device, shaderModel);

        SkinnedPipelineInputs skinnedInputs{
            .bindings = mainBindings,
            .staticSamplers = mainSamplers,
            .vertexProfile = vertexProfile,
            .psoDesc = psoDesc,
            .gbufferDesc = gbufferDesc,
            .transparentBlend = transparentBlend,
            .oitBlend = oitBlend,
            .forwardColorOnlyPS = forwardColorOnlyPS,
            .transparentOitPS = transparentOitPS,
            .transparentBackfaceDistancePS = transparentBackfaceDistancePS,
            .shadowRaster = shadowRaster,
            .pointSpotShadowRaster = pointSpotShadowRaster,
            .shadowAlphaMaskPS = shadowAlphaMaskPS,
            .toonOutlinePS = toonOutlinePS,
        };
        if (!InitializeSkinnedPipelines(device, skinnedInputs)) {
            return false;
        }

        return true;
    }

    // -------------------------------------------------------------------------

    RhiPipelineHandle RenderPipelineStateCache::MakePipelineHandle(const PipelineState& pso)
    {
        return RhiPipelineHandle{ reinterpret_cast<uint64_t>(pso.Get()) };
    }

    RhiPipelineLayoutHandle RenderPipelineStateCache::MakeLayoutHandle(const RootSignature& sig)
    {
        return RhiPipelineLayoutHandle{ reinterpret_cast<uint64_t>(sig.Get()) };
    }

    RhiDescriptorHeapHandle RenderPipelineStateCache::MakeDescriptorHeapHandle(const DescriptorHeap& heap)
    {
        return RhiDescriptorHeapHandle{ reinterpret_cast<uint64_t>(heap.Get()) };
    }
}
