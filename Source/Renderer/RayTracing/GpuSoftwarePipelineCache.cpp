// GpuSoftwarePipelineCache.cpp
// Compute pipeline (PSO / root signature) creation for GpuSoftwareRayTracer.
// Separated from the main translation unit to keep PSO authoring readable.
// Built through IRhiDevice: the device owns the root signatures and PSOs, GpuSoftwareRayTracer borrows
// them. CreateRhiPipelineLayout makes one root parameter per binding, in the order given here.
#define NOMINMAX
#include "Renderer/RayTracing/GpuSoftwareRayTracer.h"

#include <string>
#include <vector>

#include "Renderer/Resources/ShaderCompilationService.h"
import Sasami.Common;

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        // ---- Compile a compute shader via DXC (disk-cached) ----
        bool CompileComputeShader(const wchar_t* relPath, const char* entry,
                                  std::vector<uint8_t>& outBytecode,
                                  const std::string& targetProfile)
        {
            return ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                "GpuSWRT", relPath, entry, targetProfile.c_str(), outBytecode);
        }

        RhiBindingRangeDesc Table(RhiBindingType type, uint32_t baseRegister, uint32_t count)
        {
            RhiBindingRangeDesc binding{};
            binding.type = type;
            binding.baseRegister = baseRegister;
            binding.descriptorCount = count;
            return binding;
        }

        RhiBindingRangeDesc RootDescriptor(RhiBindingType type, uint32_t baseRegister)
        {
            RhiBindingRangeDesc binding{};
            binding.type = type;
            binding.baseRegister = baseRegister;
            binding.inlineRootDescriptor = true;
            binding.bufferResource = true;
            return binding;
        }

        RhiBindingRangeDesc RootConstants(uint32_t count)
        {
            RhiBindingRangeDesc binding{};
            binding.type = RhiBindingType::RootConstants;
            binding.rootConstantCount = count;
            return binding;
        }

        // Creates the layout and borrows its root signature; returns an invalid handle on failure.
        RhiPipelineLayoutHandle CreateLayout(IRHIDevice& device, const RhiBindingRangeDesc* bindings, uint32_t count,
                                             const RhiStaticSamplerDesc* sampler, const char* name,
                                             ID3D12RootSignature*& outRootSignature)
        {
            RhiPipelineLayoutDesc layoutDesc{};
            layoutDesc.bindings = bindings;
            layoutDesc.bindingCount = count;
            layoutDesc.staticSamplers = sampler;
            layoutDesc.staticSamplerCount = sampler ? 1u : 0u;
            layoutDesc.allowInputAssembler = false;
            const RhiPipelineLayoutHandle layout = device.CreateRhiPipelineLayout(layoutDesc);
            const RhiPipelineLayoutHandle bindable =
                layout.IsValid() ? device.GetBindablePipelineLayoutHandle(layout) : RhiPipelineLayoutHandle{};
            if (!bindable.IsValid()) {
                DebugLog((std::string("GpuSWRT: CreateRhiPipelineLayout (") + name + ") failed.\n").c_str());
                return {};
            }
            outRootSignature = reinterpret_cast<ID3D12RootSignature*>(static_cast<uintptr_t>(bindable.id));
            return layout;
        }

        // Compiles one kernel and creates its compute PSO on the given layout.
        bool CreatePso(IRHIDevice& device, RhiPipelineLayoutHandle layout, const wchar_t* path, const char* entry,
                       const std::string& profile, ID3D12PipelineState*& outPso)
        {
            std::vector<uint8_t> bytecode;
            if (!CompileComputeShader(path, entry, bytecode, profile)) {
                DebugLog((std::string("GpuSWRT: failed to compile ") + entry + "\n").c_str());
                return false;
            }
            RhiComputePipelineDesc desc{};
            desc.layout = layout;
            desc.shader.bytecode = bytecode.data();
            desc.shader.bytecodeSize = bytecode.size();
            desc.shader.entryPoint = entry;
            desc.shader.stage = RhiShaderStageFlags::Compute;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
            const RhiPipelineHandle bindable =
                pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
            if (!bindable.IsValid()) {
                DebugLog((std::string("GpuSWRT: CreateRhiComputePipeline (") + entry + ") failed.\n").c_str());
                return false;
            }
            outPso = reinterpret_cast<ID3D12PipelineState*>(static_cast<uintptr_t>(bindable.id));
            return true;
        }

        std::string ComputeProfile(IRHIDevice& device)
        {
            return "cs_" + ShaderCompilationService::ResolveEffectiveShaderModel(device.GetDevice(), "6_6");
        }

    } // anonymous namespace

    // =========================================================================
    // CreatePipelines — legacy shadow / reflection / AO + temporal + A-Trous
    // =========================================================================

    bool GpuSoftwareRayTracer::CreatePipelines(IRHIDevice& device)
    {
        if (!device.GetDevice()) return false;

        const std::string profile = ComputeProfile(device);

        // ---- Root signature ----
        // [0]: Root CBV  (b0) inline
        // [1]: Descriptor table: 6 SRVs  (t0-t5) – BVH data
        // [2]: Descriptor table: 1 UAV   (u0)     – output texture
        // [3]: Descriptor table: 4 SRVs  (t6-t9)  – G-Buffer (Normal, Material, Albedo, IBL prefilter)
        // [4]: Root SRV  (t12) point light structured buffer, used by legacy reflection NEE
        // [5]: Root SRV  (t13) spot light structured buffer, used by legacy reflection NEE
        // s0: linear clamp over all mips.
        {
            const RhiBindingRangeDesc bindings[6] = {
                RootDescriptor(RhiBindingType::ConstantBuffer, 0),
                Table(RhiBindingType::ShaderResource, 0, kSrvCount),
                Table(RhiBindingType::UnorderedAccess, 0, 1),
                Table(RhiBindingType::ShaderResource, kSrvCount, kGBufferSrvCount),
                RootDescriptor(RhiBindingType::ShaderResource, 12),
                RootDescriptor(RhiBindingType::ShaderResource, 13) };
            RhiStaticSamplerDesc sampler{};
            sampler.visibility = RhiShaderStageFlags::All;
            sampler.clamp = true;
            sampler.maxLod = RHI_SAMPLER_LOD_UNCLAMPED;
            const RhiPipelineLayoutHandle layout = CreateLayout(device, bindings, 6, &sampler, "legacy", m_rootSignature);
            if (!layout.IsValid()) return false;

            if (!CreatePso(device, layout, L"RayTracing/SWRT/SWRT_Shadow_CS.hlsl", "CS_Shadow", profile, m_shadowPso) ||
                !CreatePso(device, layout, L"RayTracing/SWRT/SWRT_Reflection_CS.hlsl", "CS_Reflection", profile, m_reflectionPso) ||
                !CreatePso(device, layout, L"RayTracing/SWRT/SWRT_AO_CS.hlsl", "CS_AO", profile, m_aoPso)) {
                return false;
            }
        }

        // ---- Temporal EMA root signature ----
        // Root[0]: 7 root constants  b0  (alpha_bits, size, validation flags, gbuffer size)
        // Root[1]: Descriptor table  t0-t5  (current/history reflection + surface/material metadata)
        // Root[2]: Descriptor table  u0-u2  (history + surface/material metadata write UAVs)
        // Root[3]: Reprojection CBV  b1     (current invVP + previous VP)
        {
            const RhiBindingRangeDesc bindings[4] = {
                RootConstants(7),
                Table(RhiBindingType::ShaderResource, 0, 6),
                Table(RhiBindingType::UnorderedAccess, 0, 3),
                RootDescriptor(RhiBindingType::ConstantBuffer, 1) };
            const RhiPipelineLayoutHandle layout =
                CreateLayout(device, bindings, 4, nullptr, "reflection temporal", m_reflTemporalRootSignature);
            if (!layout.IsValid()) return false;
            if (!CreatePso(device, layout, L"RayTracing/SWRT/SWRT_Reflection_Temporal_CS.hlsl",
                           "CS_ReflectionTemporal", profile, m_reflTemporalPso)) {
                return false;
            }
        }

        // ---- A-Trous root signature ----
        // Root[0]: 6 root constants b0  (step width, reflection size, phi depth, GBuffer size)
        // Root[1]: Descriptor table t0-t2 (source reflection + normal/depth + material)
        // Root[2]: Descriptor table u0    (filtered reflection output)
        {
            const RhiBindingRangeDesc bindings[3] = {
                RootConstants(6),
                Table(RhiBindingType::ShaderResource, 0, 3),
                Table(RhiBindingType::UnorderedAccess, 0, 1) };
            const RhiPipelineLayoutHandle layout =
                CreateLayout(device, bindings, 3, nullptr, "reflection A-Trous", m_reflAtrousRootSignature);
            if (!layout.IsValid()) return false;
            if (!CreatePso(device, layout, L"RayTracing/SWRT/SWRT_Reflection_ATrous_CS.hlsl",
                           "CS_ReflectionATrous", profile, m_reflAtrousPso)) {
                return false;
            }
        }

        return true;
    }

    // =========================================================================
    // CreateReSTIRPipelines
    // =========================================================================

    bool GpuSoftwareRayTracer::CreateReSTIRPipelines(IRHIDevice& device)
    {
        if (!device.GetDevice()) return false;

        const std::string profile = ComputeProfile(device);

        // ---- ReSTIR root signature ----
        // [0]: Root CBV  (b0) – ReSTIRFrameConstants
        // [1]: Descriptor table – 6 SRVs (t0-t5) BVH
        // [2]: Descriptor table – 4 SRVs (t6-t9) scratch
        // [3]: Descriptor table – 3 UAVs (u0-u2) scratch
        // [4]: Root SRV  (t12) point lights inline
        // [5]: Root SRV  (t13) spot lights inline
        // [6]: Root SRV  (t14) reservoir input inline
        // [7]: Root UAV  (u3)  reservoir output inline
        // [8]: Root SRV  (t15) prev-temporal reservoir inline
        const RhiBindingRangeDesc bindings[9] = {
            RootDescriptor(RhiBindingType::ConstantBuffer, 0),
            Table(RhiBindingType::ShaderResource, 0, kSrvCount),
            Table(RhiBindingType::ShaderResource, 6, kScratchSrvCount),
            Table(RhiBindingType::UnorderedAccess, 0, kScratchUavCount),
            RootDescriptor(RhiBindingType::ShaderResource, 12),
            RootDescriptor(RhiBindingType::ShaderResource, 13),
            RootDescriptor(RhiBindingType::ShaderResource, 14),
            RootDescriptor(RhiBindingType::UnorderedAccess, 3),
            RootDescriptor(RhiBindingType::ShaderResource, 15) };
        const RhiPipelineLayoutHandle layout = CreateLayout(device, bindings, 9, nullptr, "ReSTIR", m_restirRootSignature);
        if (!layout.IsValid()) return false;

        auto MakePso = [&](const wchar_t* path, const char* entry, ID3D12PipelineState*& out) -> bool {
            return CreatePso(device, layout, path, entry, profile, out);
        };

        if (!MakePso(L"RayTracing/SWRT/SWRT_ReSTIR_Initial_CS.hlsl",  "CS_ReSTIR_Initial",  m_restirInitialPso))  return false;
        if (!MakePso(L"RayTracing/SWRT/SWRT_ReSTIR_Temporal_CS.hlsl", "CS_ReSTIR_Temporal", m_restirTemporalPso)) return false;
        if (!MakePso(L"RayTracing/SWRT/SWRT_ReSTIR_Spatial_CS.hlsl",  "CS_ReSTIR_Spatial",  m_restirSpatialPso))  return false;
        if (!MakePso(L"RayTracing/SWRT/SWRT_ReSTIR_Shade_CS.hlsl",    "CS_ReSTIR_Shade",    m_restirShadePso))    return false;
        if (!MakePso(L"RayTracing/SWRT/SWRT_NRD_Pack_CS.hlsl",        "CS_NRD_Pack",        m_nrdPackPso))        return false;
        if (!MakePso(L"RayTracing/SWRT/SWRT_Shadow_ReSTIR_CS.hlsl",   "CS_Shadow_ReSTIR",   m_shadowReSTIRPso))   return false;
        if (!MakePso(L"RayTracing/SWRT/SWRT_Denoise_ATrous_CS.hlsl",  "CS_Denoise_ATrous",  m_restirATrousPso))   return false;

        m_restirPipelineReady = true;

        // ReSTIR GI is optional: a compile failure here leaves the DI / reflection passes above working.
        if (!MakePso(L"RayTracing/SWRT/SWRT_ReSTIR_GI_CS.hlsl", "CS_ReSTIRGI_Temporal", m_restirGITemporalPso) ||
            !MakePso(L"RayTracing/SWRT/SWRT_ReSTIR_GI_CS.hlsl", "CS_ReSTIRGI_Spatial",  m_restirGISpatialPso)) {
            m_restirGITemporalPso = nullptr;
            m_restirGISpatialPso = nullptr;
            DebugLog("GpuSWRT: ReSTIR GI pipeline creation failed; render.restirgi stays off.\n");
        }
        return true;
    }

} // namespace SasamiEngine::Renderer
