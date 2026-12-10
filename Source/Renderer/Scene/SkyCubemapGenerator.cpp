#include "Renderer/Scene/SkyCubemapGenerator.h"

#include "Renderer/Resources/ShaderCompilationService.h"

import Sasami.Common;

#include "d3dx12.h"

#include <DirectXPackedVector.h>

#include <d3dcompiler.h>

#include <algorithm>
#include <filesystem>
#include <system_error>

namespace SasamiEngine::inline Renderer::Scene
{
    namespace
    {
        // Same file-local shader loader used by RenderPipelineStateCacheSsr.cpp
        // (each PSO-building translation unit keeps its own copy rather than
        // sharing one across .cpp files).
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
    }

    bool SkyCubemapGenerator::Initialize(IRHIDevice& device, const std::string& computeProfile, SrvAllocFn srvAlloc, DescriptorHeap* srvHeap)
    {
        // The borrowed root signatures / PSOs belong to the device that made them; keep them only for the same device.
        if (m_device != &device) {
            m_fromEquirectLayout = {};
            m_fromEquirectRootSignature = nullptr;
            m_fromEquirectPipelineState = nullptr;
            m_downsampleLayout = {};
            m_downsampleRootSignature = nullptr;
            m_downsamplePipelineState = nullptr;
        }
        m_device = &device;
        m_srvAlloc = std::move(srvAlloc);
        m_srvHeap = srvHeap;
        m_ready = false;

        if (!CreateFromEquirectPipeline(device, computeProfile)) {
            DebugLog("SkyCubemapGenerator::Initialize: FromEquirect pipeline creation failed.\n");
            return false;
        }
        if (!CreateDownsamplePipeline(device, computeProfile)) {
            DebugLog("SkyCubemapGenerator::Initialize: Downsample pipeline creation failed.\n");
            return false;
        }

        m_ready = true;
        return true;
    }

    bool SkyCubemapGenerator::CreateFromEquirectPipeline(IRHIDevice& device, const std::string& computeProfile)
    {
        // Wrap-X / clamp-Y bilinear sampler: reproduces the CPU version's manual
        // bilinear tap, which wrapped the equirect's horizontal (longitude) seam
        // and clamped the vertical (latitude) poles. See SkyCubemapFromEquirect_CS.hlsl.
        RhiStaticSamplerDesc sampler{};
        sampler.visibility = RhiShaderStageFlags::All;
        sampler.clamp = true;
        sampler.wrapU = true;
        return CreatePipeline(device, computeProfile, &sampler, L"Compute/Sky/SkyCubemapFromEquirect_CS.hlsl",
                              m_fromEquirectLayout, m_fromEquirectRootSignature, m_fromEquirectPipelineState);
    }

    bool SkyCubemapGenerator::CreateDownsamplePipeline(IRHIDevice& device, const std::string& computeProfile)
    {
        return CreatePipeline(device, computeProfile, nullptr, L"Compute/Sky/SkyCubemapDownsample_CS.hlsl",
                              m_downsampleLayout, m_downsampleRootSignature, m_downsamplePipelineState);
    }

    bool SkyCubemapGenerator::CreatePipeline(IRHIDevice& device, const std::string& computeProfile,
                                             const RhiStaticSamplerDesc* sampler, const wchar_t* path,
                                             RhiPipelineLayoutHandle& layout, ID3D12RootSignature*& rootSignature,
                                             ID3D12PipelineState*& pipeline)
    {
        // The device keeps what it creates, so a retry after a partial failure reuses what already exists.
        if (!rootSignature) {
            // [0] SRV t0, [1] UAV u0, [2] 4 constants b0. CreateRhiPipelineLayout makes one root parameter per
            // binding, in this order.
            RhiBindingRangeDesc bindings[3]{};
            bindings[0].type = RhiBindingType::ShaderResource;
            bindings[1].type = RhiBindingType::UnorderedAccess;
            bindings[2].type = RhiBindingType::RootConstants;
            bindings[2].rootConstantCount = 4;
            RhiPipelineLayoutDesc layoutDesc{};
            layoutDesc.bindings = bindings;
            layoutDesc.bindingCount = 3;
            layoutDesc.staticSamplers = sampler;
            layoutDesc.staticSamplerCount = sampler ? 1 : 0;
            layoutDesc.allowInputAssembler = false;
            layout = device.CreateRhiPipelineLayout(layoutDesc);
            const RhiPipelineLayoutHandle bindableLayout =
                layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
            if (!bindableLayout.IsValid()) {
                DebugLog("SkyCubemapGenerator: CreateRhiPipelineLayout failed.\n");
                return false;
            }
            rootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindableLayout.id));
        }
        if (pipeline) {
            return true;
        }

        Microsoft::WRL::ComPtr<ID3DBlob> cs;
        if (!LoadShaderBlob(m_shaderBlobCache, path, "CSMain", computeProfile.c_str(), cs)) {
            return false;
        }
        RhiComputePipelineDesc desc{};
        desc.layout = layout;
        desc.shader.bytecode = cs->GetBufferPointer();
        desc.shader.bytecodeSize = cs->GetBufferSize();
        desc.shader.entryPoint = "CSMain";
        desc.shader.stage = RhiShaderStageFlags::Compute;
        const RhiPipelineHandle created = device.CreateRhiComputePipeline(desc);
        const RhiPipelineHandle bindable =
            created.IsValid() ? device.GetBindablePipelineHandle(created) : RhiPipelineHandle{};
        if (!bindable.IsValid()) {
            DebugLog((std::wstring(L"SkyCubemapGenerator: CreateRhiComputePipeline failed: ") + path + L"\n").c_str());
            return false;
        }
        pipeline = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
        return true;
    }

    bool SkyCubemapGenerator::UploadEquirectTexture(CommandList* cmdList,
                                                    const std::vector<float>& equirectRgb,
                                                    UINT srcWidth,
                                                    UINT srcHeight)
    {
        if (!m_device || !cmdList) {
            return false;
        }

        // Expand the tightly-packed RGB float source to RGBA16F: the shader binds
        // the equirect as a Texture2D<float4>, and there is no RGB16F DXGI format.
        const size_t texelCount = static_cast<size_t>(srcWidth) * static_cast<size_t>(srcHeight);
        std::vector<DirectX::PackedVector::HALF> halfPixels(texelCount * 4u);
        const DirectX::PackedVector::HALF alphaOne = DirectX::PackedVector::XMConvertFloatToHalf(1.0f);
        for (size_t i = 0; i < texelCount; ++i) {
            const size_t srcIdx = i * 3u;
            const size_t dstIdx = i * 4u;
            halfPixels[dstIdx + 0] = DirectX::PackedVector::XMConvertFloatToHalf(equirectRgb[srcIdx + 0]);
            halfPixels[dstIdx + 1] = DirectX::PackedVector::XMConvertFloatToHalf(equirectRgb[srcIdx + 1]);
            halfPixels[dstIdx + 2] = DirectX::PackedVector::XMConvertFloatToHalf(equirectRgb[srcIdx + 2]);
            halfPixels[dstIdx + 3] = alphaOne;
        }

        D3D12_RESOURCE_DESC texDesc = {};
        texDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        texDesc.Width = srcWidth;
        texDesc.Height = srcHeight;
        texDesc.DepthOrArraySize = 1;
        texDesc.MipLevels = 1;
        texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        texDesc.SampleDesc.Count = 1;
        texDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        texDesc.Flags = D3D12_RESOURCE_FLAG_NONE;

        CD3DX12_HEAP_PROPERTIES defaultHeapProps(D3D12_HEAP_TYPE_DEFAULT);
        m_equirectTexture.Reset();
        HRESULT hr = m_device->CreateCommittedResource(&defaultHeapProps,
                                                        D3D12_HEAP_FLAG_NONE,
                                                        &texDesc,
                                                        D3D12_RESOURCE_STATE_COPY_DEST,
                                                        nullptr,
                                                        m_equirectTexture);
        if (FAILED(hr)) {
            return false;
        }

        const UINT64 uploadBufferSize = GetRequiredIntermediateSize(m_equirectTexture.Get(), 0, 1);
        CD3DX12_HEAP_PROPERTIES uploadHeapProps(D3D12_HEAP_TYPE_UPLOAD);
        CD3DX12_RESOURCE_DESC bufferDesc = CD3DX12_RESOURCE_DESC::Buffer(uploadBufferSize);
        m_equirectUpload.Reset();
        hr = m_device->CreateCommittedResource(&uploadHeapProps,
                                                D3D12_HEAP_FLAG_NONE,
                                                &bufferDesc,
                                                D3D12_RESOURCE_STATE_GENERIC_READ,
                                                nullptr,
                                                m_equirectUpload);
        if (FAILED(hr)) {
            m_equirectTexture.Reset();
            return false;
        }

        D3D12_SUBRESOURCE_DATA subresource = {};
        subresource.pData = halfPixels.data();
        subresource.RowPitch = static_cast<LONG_PTR>(srcWidth) * 8;
        subresource.SlicePitch = subresource.RowPitch * srcHeight;
        UpdateSubresources(cmdList->Get(), m_equirectTexture.Get(), m_equirectUpload.Get(), 0, 0, 1, &subresource);

        auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(m_equirectTexture.Get(),
            D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
        cmdList->ResourceBarrier(1, &barrier);
        return true;
    }

    void SkyCubemapGenerator::TakeTransientResources(std::vector<Resource>& out)
    {
        if (m_equirectTexture.IsValid()) {
            out.push_back(std::move(m_equirectTexture));
            m_equirectTexture.Reset();
        }
        if (m_equirectUpload.IsValid()) {
            out.push_back(std::move(m_equirectUpload));
            m_equirectUpload.Reset();
        }
    }

    bool SkyCubemapGenerator::EnsureDescriptors(UINT faceSize, UINT mipLevels)
    {
        if (m_equirectSrvCpu.ptr == 0) {
            CpuDescriptorHandle cpu{};
            GpuDescriptorHandle gpu{};
            if (!m_srvAlloc || !m_srvAlloc(1, cpu, gpu)) {
                return false;
            }
            m_equirectSrvCpu = cpu;
            m_equirectSrvGpu = gpu;
        }

        if (faceSize == m_cachedFaceSize && mipLevels == m_cachedMipLevels &&
            m_mipUavGpu.size() == mipLevels && m_mipSrvGpu.size() == mipLevels - 1) {
            return true;
        }

        m_mipUavCpu.clear();
        m_mipUavGpu.clear();
        m_mipSrvCpu.clear();
        m_mipSrvGpu.clear();
        m_mipUavCpu.reserve(mipLevels);
        m_mipUavGpu.reserve(mipLevels);
        m_mipSrvCpu.reserve(mipLevels > 0 ? mipLevels - 1 : 0);
        m_mipSrvGpu.reserve(mipLevels > 0 ? mipLevels - 1 : 0);

        for (UINT m = 0; m < mipLevels; ++m) {
            CpuDescriptorHandle cpu{};
            GpuDescriptorHandle gpu{};
            if (!m_srvAlloc || !m_srvAlloc(1, cpu, gpu)) {
                return false;
            }
            m_mipUavCpu.push_back(cpu);
            m_mipUavGpu.push_back(gpu);
        }
        for (UINT m = 0; m + 1 < mipLevels; ++m) {
            CpuDescriptorHandle cpu{};
            GpuDescriptorHandle gpu{};
            if (!m_srvAlloc || !m_srvAlloc(1, cpu, gpu)) {
                return false;
            }
            m_mipSrvCpu.push_back(cpu);
            m_mipSrvGpu.push_back(gpu);
        }

        m_cachedFaceSize = faceSize;
        m_cachedMipLevels = mipLevels;
        return true;
    }

    bool SkyCubemapGenerator::Generate(CommandList* cmdList,
                                       const std::vector<float>& equirectRgb,
                                       UINT srcWidth,
                                       UINT srcHeight,
                                       UINT faceSize,
                                       Resource& outCube)
    {
        if (!IsReady() || !cmdList || faceSize == 0 || srcWidth == 0 || srcHeight == 0 ||
            equirectRgb.size() < static_cast<size_t>(srcWidth) * static_cast<size_t>(srcHeight) * 3u) {
            return false;
        }

        UINT mipLevels = 1;
        for (UINT s = faceSize; s > 1; s >>= 1) {
            ++mipLevels;
        }

        if (!UploadEquirectTexture(cmdList, equirectRgb, srcWidth, srcHeight)) {
            DebugLog("SkyCubemapGenerator::Generate: equirect upload failed.\n");
            return false;
        }

        D3D12_RESOURCE_DESC cubeDesc = {};
        cubeDesc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        cubeDesc.Width = faceSize;
        cubeDesc.Height = faceSize;
        cubeDesc.DepthOrArraySize = 6;
        cubeDesc.MipLevels = static_cast<UINT16>(mipLevels);
        cubeDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        cubeDesc.SampleDesc.Count = 1;
        cubeDesc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
        cubeDesc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;

        CD3DX12_HEAP_PROPERTIES defaultHeapProps(D3D12_HEAP_TYPE_DEFAULT);
        outCube.Reset();
        HRESULT hr = m_device->CreateCommittedResource(&defaultHeapProps,
                                                        D3D12_HEAP_FLAG_NONE,
                                                        &cubeDesc,
                                                        D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                                                        nullptr,
                                                        outCube);
        if (FAILED(hr)) {
            DebugLog("SkyCubemapGenerator::Generate: cube texture creation failed.\n");
            return false;
        }

        if (!EnsureDescriptors(faceSize, mipLevels)) {
            DebugLog("SkyCubemapGenerator::Generate: descriptor allocation failed.\n");
            return false;
        }

        ID3D12Device* nativeDevice = m_device->GetDevice();
        if (!nativeDevice) {
            return false;
        }

        // The descriptor slots above are cached/reused across calls, but the views
        // bound to them must be re-pointed at this call's freshly created outCube
        // (and equirect texture, which may have changed size) every time.
        D3D12_SHADER_RESOURCE_VIEW_DESC equirectSrvDesc = {};
        equirectSrvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        equirectSrvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
        equirectSrvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        equirectSrvDesc.Texture2D.MipLevels = 1;
        m_device->CreateShaderResourceView(m_equirectTexture, &equirectSrvDesc, m_equirectSrvCpu);

        for (UINT m = 0; m < mipLevels; ++m) {
            D3D12_UNORDERED_ACCESS_VIEW_DESC uavDesc{};
            uavDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            uavDesc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
            uavDesc.Texture2DArray.MipSlice = m;
            uavDesc.Texture2DArray.FirstArraySlice = 0;
            uavDesc.Texture2DArray.ArraySize = 6;
            nativeDevice->CreateUnorderedAccessView(outCube.Get(), nullptr, &uavDesc, m_mipUavCpu[m]);
        }
        for (UINT m = 0; m + 1 < mipLevels; ++m) {
            D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
            srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            srvDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            srvDesc.Texture2DArray.MostDetailedMip = m;
            srvDesc.Texture2DArray.MipLevels = 1;
            srvDesc.Texture2DArray.FirstArraySlice = 0;
            srvDesc.Texture2DArray.ArraySize = 6;
            m_device->CreateShaderResourceView(outCube, &srvDesc, m_mipSrvCpu[m]);
        }

        if (m_srvHeap) {
            DescriptorHeap* heaps[] = { m_srvHeap };
            cmdList->SetDescriptorHeaps(1, heaps);
        }

        cmdList->SetComputeRootSignature(m_fromEquirectRootSignature);
        cmdList->SetPipelineState(m_fromEquirectPipelineState);
        cmdList->SetComputeRootDescriptorTable(0, m_equirectSrvGpu);
        cmdList->SetComputeRootDescriptorTable(1, m_mipUavGpu[0]);
        const UINT mip0Constants[4] = { faceSize, 0, 0, 0 };
        cmdList->SetComputeRoot32BitConstants(2, 4, mip0Constants, 0);
        cmdList->Dispatch((faceSize + 7u) / 8u, (faceSize + 7u) / 8u, 6u);

        for (UINT m = 1; m < mipLevels; ++m) {
            const UINT srcSize = (std::max)(1u, faceSize >> (m - 1));
            const UINT dstSize = (std::max)(1u, faceSize >> m);

            // Subresource index for a Texture2DArray mip/face pair is
            // mipSlice + arraySlice * mipLevels (matches the ResourceUploadUtility
            // cubemap-with-mips convention noted in Skybox::UploadHdrSkyboxTexture).
            std::vector<D3D12_RESOURCE_BARRIER> toSrvBarriers;
            toSrvBarriers.reserve(7);
            toSrvBarriers.push_back(CD3DX12_RESOURCE_BARRIER::UAV(outCube.Get()));
            for (UINT face = 0; face < 6; ++face) {
                const UINT subresource = (m - 1) + face * mipLevels;
                toSrvBarriers.push_back(CD3DX12_RESOURCE_BARRIER::Transition(outCube.Get(),
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,
                    subresource));
            }
            cmdList->ResourceBarrier(static_cast<UINT>(toSrvBarriers.size()), toSrvBarriers.data());

            cmdList->SetComputeRootSignature(m_downsampleRootSignature);
            cmdList->SetPipelineState(m_downsamplePipelineState);
            cmdList->SetComputeRootDescriptorTable(0, m_mipSrvGpu[m - 1]);
            cmdList->SetComputeRootDescriptorTable(1, m_mipUavGpu[m]);
            const UINT downsampleConstants[4] = { dstSize, dstSize, srcSize, srcSize };
            cmdList->SetComputeRoot32BitConstants(2, 4, downsampleConstants, 0);
            cmdList->Dispatch((dstSize + 7u) / 8u, (dstSize + 7u) / 8u, 6u);
        }

        // Every mip except the last was left in NON_PIXEL_SHADER_RESOURCE by the
        // downsample loop above; the last mip is still UNORDERED_ACCESS (mip0's
        // initial dispatch target if mipLevels == 1, or the final downsample target
        // otherwise). Move everything to PIXEL_SHADER_RESOURCE for sampling.
        std::vector<D3D12_RESOURCE_BARRIER> finalBarriers;
        finalBarriers.reserve(static_cast<size_t>(mipLevels) * 6u);
        for (UINT face = 0; face < 6; ++face) {
            for (UINT m = 0; m < mipLevels; ++m) {
                const UINT subresource = m + face * mipLevels;
                const D3D12_RESOURCE_STATES before = (m + 1 == mipLevels)
                    ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS
                    : D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
                finalBarriers.push_back(CD3DX12_RESOURCE_BARRIER::Transition(outCube.Get(),
                    before, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, subresource));
            }
        }
        cmdList->ResourceBarrier(static_cast<UINT>(finalBarriers.size()), finalBarriers.data());

        DebugLog(("SkyCubemapGenerator: recorded the GPU sky cube (face " + std::to_string(faceSize) + ", " +
                  std::to_string(mipLevels) + " mips).\n").c_str());
        return true;
    }
}
