#include "Renderer/Scene/AtmosphereSkyGenerator.h"

#include "Renderer/Resources/RenderPipelineStateCacheLog.h"
#include "Renderer/Resources/ShaderCompilationService.h"

#include "Common/Tools/DebugOutput.h"

#include "d3dx12.h"

#include <d3dcompiler.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <vector>

namespace SasamiEngine::Renderer::Scene
{
    namespace
    {
        // Same file-local shader loader as SkyCubemapGenerator.cpp (each PSO-building translation unit keeps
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

        void NormalizeInto(const float in[3], float out[4], const float fallback[3])
        {
            const float length = std::sqrt(in[0] * in[0] + in[1] * in[1] + in[2] * in[2]);
            const float* src = length > 1e-8f ? in : fallback;
            const float scale = length > 1e-8f ? 1.0f / length : 1.0f;
            out[0] = src[0] * scale;
            out[1] = src[1] * scale;
            out[2] = src[2] * scale;
        }

        UINT Groups(UINT size)
        {
            return (size + 7u) / 8u;
        }

        const wchar_t* KernelPath(int kernel)
        {
            static const wchar_t* const kPaths[] = {
                L"Compute/Sky/AtmosphereTransmittance_CS.hlsl",
                L"Compute/Sky/AtmosphereMultiScattering_CS.hlsl",
                L"Compute/Sky/AtmosphereSkyView_CS.hlsl",
                L"Compute/Sky/AtmosphereSkyCube_CS.hlsl",
                L"Compute/Sky/AtmosphereCubeDownsample_CS.hlsl",
                L"Compute/Sky/AtmosphereIrradiance_CS.hlsl",
                L"Compute/Sky/AtmospherePrefilter_CS.hlsl",
                L"Compute/Sky/AtmosphereSkyMean_CS.hlsl",
                L"Compute/Sky/AtmosphereAerialPerspective_CS.hlsl",
            };
            return kPaths[kernel];
        }

        constexpr D3D12_RESOURCE_STATES kReadable =
            D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
    }

    bool AtmosphereSkyGenerator::Initialize(IRHIDevice& device, const std::string& computeProfile, SrvAllocFn srvAlloc,
                                            DescriptorHeap* srvHeap)
    {
        m_device = &device;
        m_srvAlloc = std::move(srvAlloc);
        m_srvHeap = srvHeap;
        m_ready = false;

        if (!CreateRootSignature(device)) {
            DebugLog("AtmosphereSkyGenerator::Initialize: root signature creation failed.\n");
            return false;
        }
        for (int k = 0; k < static_cast<int>(Kernel::Count); ++k) {
            if (!CreatePipeline(device, computeProfile, static_cast<Kernel>(k))) {
                DebugLog("AtmosphereSkyGenerator::Initialize: pipeline creation failed.\n");
                return false;
            }
        }
        if (!CreateResources(device)) {
            DebugLog("AtmosphereSkyGenerator::Initialize: texture creation failed.\n");
            return false;
        }
        if (!CreateDescriptors()) {
            DebugLog("AtmosphereSkyGenerator::Initialize: descriptor allocation failed.\n");
            return false;
        }
        m_ready = true;
        return true;
    }

    bool AtmosphereSkyGenerator::CreateRootSignature(IRHIDevice& device)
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
            LogFail("AtmosphereSkyGenerator: SerializeRootSignature", hr);
            return false;
        }
        hr = device.CreateRootSignature(0, sig->GetBufferPointer(), sig->GetBufferSize(), m_rootSignature);
        if (FAILED(hr)) {
            LogFail("AtmosphereSkyGenerator: CreateRootSignature", hr);
            return false;
        }
        return true;
    }

    bool AtmosphereSkyGenerator::CreatePipeline(IRHIDevice& device, const std::string& computeProfile, Kernel kernel)
    {
        const int index = static_cast<int>(kernel);
        Microsoft::WRL::ComPtr<ID3DBlob> cs;
        if (!LoadShaderBlob(m_shaderBlobCache, KernelPath(index), "CSMain", computeProfile.c_str(), cs)) {
            return false;
        }
        D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
        pso.pRootSignature = m_rootSignature.Get();
        pso.CS = { cs->GetBufferPointer(), cs->GetBufferSize() };
        const HRESULT hr = device.CreateComputePipelineState(pso, m_pipelines[index]);
        if (FAILED(hr)) {
            LogFail("AtmosphereSkyGenerator: CreateComputePipelineState", hr);
            return false;
        }
        return true;
    }

    bool AtmosphereSkyGenerator::CreateResources(IRHIDevice& device)
    {
        const auto create = [&device](UINT width, UINT height, UINT16 slices, UINT16 mips, const wchar_t* name,
                                      Resource& out) {
            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
            desc.Width = width;
            desc.Height = height;
            desc.DepthOrArraySize = slices;
            desc.MipLevels = mips;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
            out.Reset();
            if (FAILED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                      D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, out))) {
                return false;
            }
            if (out.Get()) {
                out.Get()->SetName(name);
            }
            return true;
        };
        const bool textures =
            create(kTransmittanceWidth, kTransmittanceHeight, 1, 1, L"atmosphereTransmittanceLut", m_transmittanceLut) &&
            create(kMultiScatteringSize, kMultiScatteringSize, 1, 1, L"atmosphereMultiScatteringLut", m_multiScatteringLut) &&
            create(kSkyViewWidth, kSkyViewHeight, 1, 1, L"atmosphereSkyViewLut", m_skyViewLut) &&
            create(kSkyFaceSize, kSkyFaceSize, 6, kSkyMips, L"atmosphereSkyCube", m_skyCube) &&
            create(kIrradianceFaceSize, kIrradianceFaceSize, 6, 1, L"atmosphereIrradianceCube", m_irradianceCube) &&
            create(kPrefilterFaceSize, kPrefilterFaceSize, 6, kPrefilterMips, L"atmospherePrefilterCube", m_prefilterCube);
        if (!textures) {
            return false;
        }
        {
            D3D12_RESOURCE_DESC desc = {};
            desc.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE3D;
            desc.Width = kAerialSize;
            desc.Height = kAerialSize;
            desc.DepthOrArraySize = static_cast<UINT16>(kAerialSize);
            desc.MipLevels = 1;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.SampleDesc.Count = 1;
            desc.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
            desc.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
            const CD3DX12_HEAP_PROPERTIES heap(D3D12_HEAP_TYPE_DEFAULT);
            m_aerialVolume.Reset();
            if (FAILED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc,
                                                      D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, m_aerialVolume))) {
                return false;
            }
            if (m_aerialVolume.Get()) {
                m_aerialVolume.Get()->SetName(L"atmosphereAerialPerspectiveVolume");
            }
        }

        // Sky mean (TD-3): a 16-byte UAV buffer and persistently mapped readback copies of it.
        const auto buffer = [&device](D3D12_HEAP_TYPE heapType, D3D12_RESOURCE_FLAGS flags, D3D12_RESOURCE_STATES state,
                                      const wchar_t* name, Resource& out) {
            const CD3DX12_HEAP_PROPERTIES heap(heapType);
            const CD3DX12_RESOURCE_DESC desc = CD3DX12_RESOURCE_DESC::Buffer(16, flags);
            out.Reset();
            if (FAILED(device.CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr, out))) {
                return false;
            }
            if (out.Get()) {
                out.Get()->SetName(name);
            }
            return true;
        };
        if (!buffer(D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS,
                    D3D12_RESOURCE_STATE_UNORDERED_ACCESS, L"atmosphereSkyMean", m_skyMeanBuffer)) {
            return false;
        }
        for (UINT i = 0; i < kMeanReadbackSlots; ++i) {
            if (!buffer(D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_FLAG_NONE, D3D12_RESOURCE_STATE_COPY_DEST,
                        L"atmosphereSkyMeanReadback", m_skyMeanReadback[i])) {
                return false;
            }
            void* mapped = nullptr;
            if (FAILED(m_skyMeanReadback[i].Map(0, nullptr, &mapped)) || !mapped) {
                return false;
            }
            m_skyMeanMapped[i] = static_cast<const float*>(mapped);
        }
        return true;
    }

    bool AtmosphereSkyGenerator::GetSkyMeanLuminance(float& out) const
    {
        if (m_recordedFrames < kMeanReadLag || !m_skyMeanMapped[0]) {
            return false;
        }
        // Slot of the record kMeanReadLag records before the latest one (m_recordedFrames counts records).
        const UINT slot = (m_recordedFrames - kMeanReadLag) % kMeanReadbackSlots;
        out = m_skyMeanMapped[slot][0];
        return true;
    }

    bool AtmosphereSkyGenerator::CreateDescriptors()
    {
        ID3D12Device* nativeDevice = m_device ? m_device->GetDevice() : nullptr;
        if (!nativeDevice || !m_srvAlloc) {
            return false;
        }
        m_descriptorIncrement = m_device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

        const auto srv2d = [this](Resource& resource, CpuDescriptorHandle cpu) {
            D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
            desc.Texture2D.MipLevels = 1;
            m_device->CreateShaderResourceView(resource, &desc, cpu);
        };

        CpuDescriptorHandle tableCpu{};
        if (!m_srvAlloc(4, tableCpu, m_srvTable)) {
            return false;
        }
        const auto slot = [this, tableCpu](UINT i) {
            return CpuDescriptorHandle{ tableCpu.ptr + static_cast<SIZE_T>(i) * m_descriptorIncrement };
        };
        srv2d(m_transmittanceLut, slot(0));
        srv2d(m_multiScatteringLut, slot(1));
        srv2d(m_skyViewLut, slot(2));
        {
            D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURECUBE;
            desc.TextureCube.MipLevels = kSkyMips;
            m_device->CreateShaderResourceView(m_skyCube, &desc, slot(3));
        }

        for (UINT m = 0; m + 1 < kSkyMips; ++m) {
            CpuDescriptorHandle cpu{};
            if (!m_srvAlloc(1, cpu, m_skyMipSrv[m])) {
                return false;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2DARRAY;
            desc.Texture2DArray.MostDetailedMip = m;
            desc.Texture2DArray.MipLevels = 1;
            desc.Texture2DArray.ArraySize = 6;
            m_device->CreateShaderResourceView(m_skyCube, &desc, cpu);
        }

        const auto uav = [this, nativeDevice](Resource& resource, bool array, UINT mip, GpuDescriptorHandle& outGpu) {
            CpuDescriptorHandle cpu{};
            if (!m_srvAlloc(1, cpu, outGpu)) {
                return false;
            }
            D3D12_UNORDERED_ACCESS_VIEW_DESC desc{};
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            if (array) {
                desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2DARRAY;
                desc.Texture2DArray.MipSlice = mip;
                desc.Texture2DArray.ArraySize = 6;
            } else {
                desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
                desc.Texture2D.MipSlice = mip;
            }
            nativeDevice->CreateUnorderedAccessView(resource.Get(), nullptr, &desc, cpu);
            return true;
        };
        if (!uav(m_transmittanceLut, false, 0, m_transmittanceUav) ||
            !uav(m_multiScatteringLut, false, 0, m_multiScatteringUav) ||
            !uav(m_skyViewLut, false, 0, m_skyViewUav) ||
            !uav(m_irradianceCube, true, 0, m_irradianceUav)) {
            return false;
        }
        for (UINT m = 0; m < kSkyMips; ++m) {
            if (!uav(m_skyCube, true, m, m_skyMipUav[m])) {
                return false;
            }
        }
        for (UINT m = 0; m < kPrefilterMips; ++m) {
            if (!uav(m_prefilterCube, true, m, m_prefilterMipUav[m])) {
                return false;
            }
        }
        {
            CpuDescriptorHandle cpu{};
            if (!m_srvAlloc(1, cpu, m_skyMeanUav)) {
                return false;
            }
            D3D12_UNORDERED_ACCESS_VIEW_DESC desc{};
            desc.Format = DXGI_FORMAT_UNKNOWN;
            desc.ViewDimension = D3D12_UAV_DIMENSION_BUFFER;
            desc.Buffer.NumElements = 1;
            desc.Buffer.StructureByteStride = 16;
            nativeDevice->CreateUnorderedAccessView(m_skyMeanBuffer.Get(), nullptr, &desc, cpu);
        }
        {
            CpuDescriptorHandle cpu{};
            if (!m_srvAlloc(1, cpu, m_aerialUav)) {
                return false;
            }
            D3D12_UNORDERED_ACCESS_VIEW_DESC desc{};
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE3D;
            desc.Texture3D.WSize = kAerialSize;
            nativeDevice->CreateUnorderedAccessView(m_aerialVolume.Get(), nullptr, &desc, cpu);
        }
        {
            CpuDescriptorHandle cpu{};
            if (!m_srvAlloc(1, cpu, m_aerialSrv)) {
                return false;
            }
            D3D12_SHADER_RESOURCE_VIEW_DESC desc = {};
            desc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            desc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
            desc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D;
            desc.Texture3D.MipLevels = 1;
            m_device->CreateShaderResourceView(m_aerialVolume, &desc, cpu);
        }
        return true;
    }

    bool AtmosphereSkyGenerator::Record(CommandList* cmdList, const AtmosphereSkySettings& settings)
    {
        if (!m_ready || !cmdList) {
            return false;
        }

        const bool rebuildLuts = !m_lutsValid || settings.mieScale != m_lutMieScale ||
                                 settings.groundAlbedo != m_lutGroundAlbedo;

        AtmosphereConstants constants{};
        const float up[3] = { 0.0f, 1.0f, 0.0f };
        const float down[3] = { 0.0f, -1.0f, 0.0f };
        const float pole[3] = { 0.0f, -0.5f, 0.866f };
        NormalizeInto(settings.toSun, constants.sun, up);
        constants.sun[3] = settings.mieScale;
        std::copy(settings.sunIlluminance, settings.sunIlluminance + 3, constants.sunIllum);
        constants.sunIllum[3] = settings.skyScale;
        NormalizeInto(settings.toMoon, constants.moon, down);
        constants.moon[3] = settings.groundAlbedo;
        std::copy(settings.moonIlluminance, settings.moonIlluminance + 3, constants.moonIllum);
        constants.moonIllum[3] = settings.viewerAltitude * 1.0e-3f;
        constants.stars[0] = settings.starsInCube ? settings.starIntensity : 0.0f;
        constants.stars[1] = settings.starRotation;
        constants.stars[2] = settings.horizonBlend;
        constants.stars[3] = settings.discRadius;
        NormalizeInto(settings.starAxis, constants.starAxis, pole);
        // A negative cap tells AtmosphereSkyCube_CS to leave the moon disc out (TD-4a: the skybox draws it).
        constants.starAxis[3] = settings.moonPerPixel ? -settings.discMaxPerIlluminance : settings.discMaxPerIlluminance;
        constants.filter[1] = static_cast<float>(kSkyMips);
        constants.filter[2] = static_cast<float>(kSkyFaceSize);

        const auto dispatch = [&](Kernel kernel, GpuDescriptorHandle output, UINT width, UINT height, UINT depth,
                                  UINT sourceSize, float roughness, float sampleCount, UINT firstFace = 0) {
            constants.size[0] = width;
            constants.size[1] = height;
            constants.size[2] = sourceSize;
            constants.size[3] = firstFace;
            constants.filter[0] = roughness;
            constants.filter[3] = sampleCount;
            cmdList->SetPipelineState(m_pipelines[static_cast<int>(kernel)]);
            cmdList->SetComputeRoot32BitConstants(0, sizeof(AtmosphereConstants) / 4, &constants, 0);
            cmdList->SetComputeRootDescriptorTable(2, output);
            cmdList->Dispatch(Groups(width), Groups(height), depth);
        };
        const auto transition = [](Resource& resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after,
                                   UINT subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES) {
            return CD3DX12_RESOURCE_BARRIER::Transition(resource.Get(), before, after, subresource);
        };

        // Everything this Record writes goes back to UAV; the LUTs only when they are rebuilt.
        if (m_outputsReadable) {
            std::vector<D3D12_RESOURCE_BARRIER> toUav = {
                transition(m_skyViewLut, kReadable, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                transition(m_skyCube, kReadable, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                transition(m_irradianceCube, kReadable, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
                transition(m_prefilterCube, kReadable, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
            };
            if (rebuildLuts) {
                toUav.push_back(transition(m_transmittanceLut, kReadable, D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
                toUav.push_back(transition(m_multiScatteringLut, kReadable, D3D12_RESOURCE_STATE_UNORDERED_ACCESS));
            }
            cmdList->ResourceBarrier(static_cast<UINT>(toUav.size()), toUav.data());
        }

        if (m_srvHeap) {
            DescriptorHeap* heaps[] = { m_srvHeap };
            cmdList->SetDescriptorHeaps(1, heaps);
        }
        cmdList->SetComputeRootSignature(m_rootSignature);
        cmdList->SetComputeRootDescriptorTable(1, m_srvTable);
        cmdList->SetComputeRootDescriptorTable(3, m_skyMipSrv[0]);

        // The LUTs stay readable between frames; on the first Record (still UAV) they are always rebuilt.
        if (rebuildLuts) {
            dispatch(Kernel::Transmittance, m_transmittanceUav, kTransmittanceWidth, kTransmittanceHeight, 1, 0, 0.0f, 0.0f);
            const D3D12_RESOURCE_BARRIER t = transition(m_transmittanceLut, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadable);
            cmdList->ResourceBarrier(1, &t);
            dispatch(Kernel::MultiScattering, m_multiScatteringUav, kMultiScatteringSize, kMultiScatteringSize, 1, 0, 0.0f, 0.0f);
            const D3D12_RESOURCE_BARRIER ms = transition(m_multiScatteringLut, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadable);
            cmdList->ResourceBarrier(1, &ms);
            m_lutsValid = true;
            m_lutMieScale = settings.mieScale;
            m_lutGroundAlbedo = settings.groundAlbedo;
            ++m_lutBuilds;
        }

        dispatch(Kernel::SkyView, m_skyViewUav, kSkyViewWidth, kSkyViewHeight, 1, 0, 0.0f, 0.0f);
        {
            const D3D12_RESOURCE_BARRIER b = transition(m_skyViewLut, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadable);
            cmdList->ResourceBarrier(1, &b);
        }

        dispatch(Kernel::SkyCube, m_skyMipUav[0], kSkyFaceSize, kSkyFaceSize, 6, 0, 0.0f, 0.0f);
        for (UINT m = 1; m < kSkyMips; ++m) {
            // Mip m-1 becomes the source; mip m is still UAV.
            std::vector<D3D12_RESOURCE_BARRIER> barriers;
            barriers.reserve(7);
            barriers.push_back(CD3DX12_RESOURCE_BARRIER::UAV(m_skyCube.Get()));
            for (UINT face = 0; face < 6; ++face) {
                barriers.push_back(transition(m_skyCube, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadable,
                                              (m - 1) + face * kSkyMips));
            }
            cmdList->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
            const UINT dst = (std::max)(1u, kSkyFaceSize >> m);
            const UINT src = (std::max)(1u, kSkyFaceSize >> (m - 1));
            cmdList->SetComputeRootDescriptorTable(3, m_skyMipSrv[m - 1]);
            dispatch(Kernel::Downsample, m_skyMipUav[m], dst, dst, 6, src, 0.0f, 0.0f);
        }
        {
            std::vector<D3D12_RESOURCE_BARRIER> barriers;
            for (UINT face = 0; face < 6; ++face) {
                barriers.push_back(transition(m_skyCube, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadable,
                                              (kSkyMips - 1) + face * kSkyMips));
            }
            cmdList->ResourceBarrier(static_cast<UINT>(barriers.size()), barriers.data());
        }

        // The IBL reads every sky-cube mip through t3. TD-3c time slice: faces [first, first + count) this frame,
        // wrapping round 6; the first Record after (re)start does all six so no face is left uninitialised.
        const UINT facesPerFrame = m_iblFullPending ? 6u : (std::clamp)(settings.iblFacesPerFrame, 1u, 6u);
        UINT face = m_iblNextFace % 6u;
        for (UINT done = 0; done < facesPerFrame;) {
            const UINT run = (std::min)(facesPerFrame - done, 6u - face);
            dispatch(Kernel::Irradiance, m_irradianceUav, kIrradianceFaceSize, kIrradianceFaceSize, run, 0, 0.0f, 256.0f, face);
            for (UINT m = 0; m < kPrefilterMips; ++m) {
                const UINT size = (std::max)(1u, kPrefilterFaceSize >> m);
                const float roughness = kPrefilterMips > 1 ? static_cast<float>(m) / static_cast<float>(kPrefilterMips - 1) : 0.0f;
                dispatch(Kernel::Prefilter, m_prefilterMipUav[m], size, size, run, 0, roughness, 128.0f, face);
            }
            done += run;
            face = (face + run) % 6u;
        }
        m_iblNextFace = face;
        m_iblFullPending = false;
        m_lastIblFacesPerFrame = facesPerFrame;
        {
            const D3D12_RESOURCE_BARRIER barriers[2] = {
                transition(m_irradianceCube, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadable),
                transition(m_prefilterCube, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadable),
            };
            cmdList->ResourceBarrier(2, barriers);
        }

        // AP-1: aerial perspective volume for this frame's camera. Only the LUTs are read (t0, t1).
        m_aerialBuilt = false;
        if (m_aerialCamera.enabled) {
            if (m_aerialReadable) {
                const D3D12_RESOURCE_BARRIER b = transition(m_aerialVolume, kReadable, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
                cmdList->ResourceBarrier(1, &b);
            }
            AtmosphereConstants saved = constants;
            const float fallbackForward[3] = { 0.0f, 0.0f, 1.0f };
            const float fallbackRight[3] = { 1.0f, 0.0f, 0.0f };
            NormalizeInto(m_aerialCamera.forward, constants.stars, fallbackForward);
            constants.stars[3] = m_aerialCamera.tanHalfFovY;
            NormalizeInto(m_aerialCamera.right, constants.starAxis, fallbackRight);
            constants.starAxis[3] = m_aerialCamera.aspectRatio;
            NormalizeInto(m_aerialCamera.up, constants.filter, up);
            const float maxKm = (std::max)(m_aerialCamera.maxKm, 1e-3f);
            constants.size[0] = kAerialSize;
            constants.size[1] = kAerialSize;
            constants.size[2] = kAerialSize;
            cmdList->SetPipelineState(m_pipelines[static_cast<int>(Kernel::AerialPerspective)]);
            constants.filter[3] = maxKm;
            cmdList->SetComputeRoot32BitConstants(0, sizeof(AtmosphereConstants) / 4, &constants, 0);
            cmdList->SetComputeRootDescriptorTable(2, m_aerialUav);
            cmdList->Dispatch(Groups(kAerialSize), Groups(kAerialSize), 1);
            const D3D12_RESOURCE_BARRIER b = transition(m_aerialVolume, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, kReadable);
            cmdList->ResourceBarrier(1, &b);
            constants = saved;
            m_aerialReadable = true;
            m_aerialBuilt = true;
        }

        // Sky mean (TD-3) from the now readable sky cube, then into this record's readback slot.
        dispatch(Kernel::SkyMean, m_skyMeanUav, 1, 1, 1, 0, 0.0f, 0.0f);
        {
            const D3D12_RESOURCE_BARRIER b =
                transition(m_skyMeanBuffer, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
            cmdList->ResourceBarrier(1, &b);
            cmdList->CopyBufferRegion(m_skyMeanReadback[m_recordedFrames % kMeanReadbackSlots], 0, m_skyMeanBuffer, 0, 16);
            const D3D12_RESOURCE_BARRIER back =
                transition(m_skyMeanBuffer, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
            cmdList->ResourceBarrier(1, &back);
        }

        m_outputsReadable = true;
        ++m_recordedFrames;
        return true;
    }
}
