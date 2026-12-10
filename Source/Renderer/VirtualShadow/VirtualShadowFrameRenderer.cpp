#include "Renderer/VirtualShadow/VirtualShadowFrameRenderer.h"

#include "Renderer/VirtualShadow/VirtualShadowClipmap.h"
#include "Renderer/VirtualShadow/VirtualShadowPageMarker.h"
#include "Renderer/Resources/ShaderCompilationService.h"
#include "Renderer/RHI/RhiBufferHelpers.h"
import Sasami.Common;

#include <algorithm>
#include <cstdio>
#include <sstream>
#include <vector>

namespace SasamiEngine::inline Renderer::VirtualShadow
{
    namespace
    {
        using namespace RHI::RhiBufferHelpers;

        constexpr uint32_t kMarkGroupSize = 8;
        constexpr uint32_t kClearGroupSize = 64;
        constexpr uint64_t kLevelDataOffset = 256;
        constexpr uint64_t kUploadBytes = kLevelDataOffset + VSM_MAX_LEVELS * 4 * sizeof(float);
        constexpr uint32_t kLevelConstantStride = 256;   // D3D12 CBV alignment
        constexpr uint64_t kCounterBytes = VSM_COUNTER_COUNT * sizeof(uint32_t);
        constexpr uint32_t kStatusLogInterval = 240;

        // Compute layout (VirtualShadowPages_CS.hlsl, frame path): t0, t1, u0, u1, u2, u3, t3 table.
        enum ComputeSlot : uint32_t
        {
            COMPUTE_PARAMS = 0,
            COMPUTE_LEVELS,
            COMPUTE_FLAGS,
            COMPUTE_PAGE_TABLE,
            COMPUTE_COUNTERS,
            COMPUTE_POOL,
            COMPUTE_SCENE_DEPTH,
            COMPUTE_SLOT_COUNT,
        };

        // Raster layout (VirtualShadowSceneRaster.hlsl). Slot 2 is b0 because the scene's shadow
        // draw callback binds each item's CameraCB at root 2, as in the main layout.
        enum RasterSlot : uint32_t
        {
            RASTER_LEVEL_CB = 0,
            RASTER_PAGE_TABLE,
            RASTER_CAMERA_CB,
            RASTER_POOL,
            RASTER_SLOT_COUNT,
        };

        RhiBindingRangeDesc MakeBinding(RhiBindingType type, RhiShaderStageFlags visibility, uint32_t baseRegister,
                                        bool inlineRoot, bool bufferResource)
        {
            RhiBindingRangeDesc binding{};
            binding.type = type;
            binding.visibility = visibility;
            binding.baseRegister = baseRegister;
            binding.descriptorCount = 1;
            binding.inlineRootDescriptor = inlineRoot;
            binding.bufferResource = bufferResource;
            return binding;
        }

        RhiPipelineHandle CreateComputePipeline(IRhiDevice& device, RhiPipelineLayoutHandle layout, const char* entry)
        {
            std::vector<uint8_t> bytecode;
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "VirtualShadowPages", L"Compute/Shadow/VirtualShadowPages_CS.hlsl", entry, "cs_6_0", bytecode)
                || bytecode.empty())
            {
                return {};
            }
            RhiComputePipelineDesc desc{};
            desc.layout = layout;
            desc.shader.bytecode = bytecode.data();
            desc.shader.bytecodeSize = bytecode.size();
            desc.shader.entryPoint = entry;
            desc.shader.stage = RhiShaderStageFlags::Compute;
            const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(desc);
            return pipeline.IsValid() ? device.GetBindablePipelineHandle(pipeline) : RhiPipelineHandle{};
        }

        bool CompileRasterStage(const char* entry, const char* profile, RhiShaderStageFlags stage,
                                std::vector<uint8_t>& outBytecode, RhiShaderModuleDesc& outDesc)
        {
            if (!ShaderCompilationService::GetOrCompileShaderBytecodeDxc(
                    "VirtualShadowSceneRaster", L"Raster/Shadow/VirtualShadowSceneRaster.hlsl", entry, profile, outBytecode)
                || outBytecode.empty())
            {
                return false;
            }
            outDesc.bytecode = outBytecode.data();
            outDesc.bytecodeSize = outBytecode.size();
            outDesc.entryPoint = entry;
            outDesc.stage = stage;
            return true;
        }
    }

    bool VirtualShadowFrameRenderer::Initialize(IRhiDevice& device, std::string& outError)
    {
        if (m_device != nullptr)
        {
            return true;
        }
        if (device.GetRhiBackendApi() != RhiBackendApi::DirectX12)
        {
            outError = "VirtualShadowFrameRenderer: only the D3D12 backend is supported";
            return false;
        }
        if (m_settings.LevelCount() < 1 || static_cast<uint32_t>(m_settings.LevelCount()) > VSM_MAX_LEVELS)
        {
            outError = "VirtualShadowFrameRenderer: level count must be in 1..32";
            return false;
        }
        m_device = &device;
        if (!CreatePipelines(outError) || !CreateBuffers(outError) ||
            !m_pageBuilder.Initialize(device, outError) || !m_rasterizer.Initialize(device, outError))
        {
            Shutdown();
            return false;
        }
        DebugLog("[VirtualShadow] frame renderer initialized\n");
        return true;
    }

    bool VirtualShadowFrameRenderer::CreatePipelines(std::string& outError)
    {
        IRhiDevice& device = *m_device;
        const RhiShaderStageFlags cs = RhiShaderStageFlags::Compute;
        RhiBindingRangeDesc computeBindings[COMPUTE_SLOT_COUNT]{};
        computeBindings[COMPUTE_PARAMS] = MakeBinding(RhiBindingType::ShaderResource, cs, 0, true, true);
        computeBindings[COMPUTE_LEVELS] = MakeBinding(RhiBindingType::ShaderResource, cs, 1, true, true);
        computeBindings[COMPUTE_FLAGS] = MakeBinding(RhiBindingType::UnorderedAccess, cs, 0, true, true);
        computeBindings[COMPUTE_PAGE_TABLE] = MakeBinding(RhiBindingType::UnorderedAccess, cs, 1, true, true);
        computeBindings[COMPUTE_COUNTERS] = MakeBinding(RhiBindingType::UnorderedAccess, cs, 2, true, true);
        computeBindings[COMPUTE_POOL] = MakeBinding(RhiBindingType::UnorderedAccess, cs, 3, true, true);
        computeBindings[COMPUTE_SCENE_DEPTH] = MakeBinding(RhiBindingType::ShaderResource, cs, 3, false, false);
        RhiPipelineLayoutDesc computeLayoutDesc{};
        computeLayoutDesc.bindings = computeBindings;
        computeLayoutDesc.bindingCount = COMPUTE_SLOT_COUNT;
        computeLayoutDesc.allowInputAssembler = false;
        const RhiPipelineLayoutHandle computeLayout = device.CreateRhiPipelineLayout(computeLayoutDesc);
        if (!computeLayout.IsValid())
        {
            outError = "VirtualShadowFrameRenderer: failed to create the compute layout";
            return false;
        }
        m_computeLayout = device.GetBindablePipelineLayoutHandle(computeLayout);
        m_clearPipeline = CreateComputePipeline(device, computeLayout, "CSClear");
        m_markScenePipeline = CreateComputePipeline(device, computeLayout, "CSMarkScene");
        m_allocatePipeline = CreateComputePipeline(device, computeLayout, "CSAllocate");
        m_clearPoolPipeline = CreateComputePipeline(device, computeLayout, "CSClearPool");
        if (!m_computeLayout.IsValid() || !m_clearPipeline.IsValid() || !m_markScenePipeline.IsValid() ||
            !m_allocatePipeline.IsValid() || !m_clearPoolPipeline.IsValid())
        {
            outError = "VirtualShadowFrameRenderer: failed to create the VirtualShadowPages_CS.hlsl pipelines";
            return false;
        }

        const RhiShaderStageFlags vsPs = RhiShaderStageFlags::Vertex | RhiShaderStageFlags::Pixel;
        RhiBindingRangeDesc rasterBindings[RASTER_SLOT_COUNT]{};
        rasterBindings[RASTER_LEVEL_CB] = MakeBinding(RhiBindingType::ConstantBuffer, vsPs, 1, true, false);
        rasterBindings[RASTER_PAGE_TABLE] = MakeBinding(RhiBindingType::UnorderedAccess, vsPs, 0, true, true);
        rasterBindings[RASTER_CAMERA_CB] = MakeBinding(RhiBindingType::ConstantBuffer, vsPs, 0, true, false);
        rasterBindings[RASTER_POOL] = MakeBinding(RhiBindingType::UnorderedAccess, vsPs, 1, true, true);
        RhiPipelineLayoutDesc rasterLayoutDesc{};
        rasterLayoutDesc.bindings = rasterBindings;
        rasterLayoutDesc.bindingCount = RASTER_SLOT_COUNT;
        rasterLayoutDesc.allowInputAssembler = true;
        const RhiPipelineLayoutHandle rasterLayout = device.CreateRhiPipelineLayout(rasterLayoutDesc);
        if (!rasterLayout.IsValid())
        {
            outError = "VirtualShadowFrameRenderer: failed to create the raster layout";
            return false;
        }

        std::vector<uint8_t> vsBytecode;
        std::vector<uint8_t> psBytecode;
        RhiShaderModuleDesc shaders[2]{};
        if (!CompileRasterStage("VSMain", "vs_6_0", RhiShaderStageFlags::Vertex, vsBytecode, shaders[0]) ||
            !CompileRasterStage("PSMain", "ps_6_0", RhiShaderStageFlags::Pixel, psBytecode, shaders[1]))
        {
            outError = "VirtualShadowFrameRenderer: failed to compile VirtualShadowSceneRaster.hlsl";
            return false;
        }
        // Scene vertices are 48 bytes with POSITION first; only the position is fetched (as ShadowDepth_VS).
        RhiVertexBindingDesc vertexBinding{};
        vertexBinding.binding = 0;
        vertexBinding.stride = 48;
        vertexBinding.inputRate = RhiInputRate::PerVertex;
        RhiVertexAttributeDesc position{};
        position.semantic = "POSITION";
        position.format = RhiFormat::R32G32B32Float;
        position.binding = 0;
        position.offset = 0;

        // As GpuVirtualShadowRasterizer: no targets, both windings, depth clip off (pancaking).
        RhiGraphicsPipelineDesc pipelineDesc{};
        pipelineDesc.layout = rasterLayout;
        pipelineDesc.shaders = shaders;
        pipelineDesc.shaderCount = 2;
        pipelineDesc.vertexBindings = &vertexBinding;
        pipelineDesc.vertexBindingCount = 1;
        pipelineDesc.vertexAttributes = &position;
        pipelineDesc.vertexAttributeCount = 1;
        pipelineDesc.topology = RhiPrimitiveTopology::TriangleList;
        pipelineDesc.raster.cullMode = RhiCullMode::None;
        pipelineDesc.raster.depthClipEnabled = false;
        pipelineDesc.depthStencil.depthTestEnabled = false;
        pipelineDesc.depthStencil.depthWriteEnabled = false;
        pipelineDesc.blend.colorWriteEnabled = false;
        const RhiPipelineHandle pipeline = device.CreateRhiGraphicsPipeline(pipelineDesc);
        if (!pipeline.IsValid())
        {
            outError = "VirtualShadowFrameRenderer: failed to create the raster pipeline";
            return false;
        }
        m_rasterLayout = device.GetBindablePipelineLayoutHandle(rasterLayout);
        m_rasterPipeline = device.GetBindablePipelineHandle(pipeline);
        if (!m_rasterLayout.IsValid() || !m_rasterPipeline.IsValid())
        {
            outError = "VirtualShadowFrameRenderer: failed to resolve the raster pipeline handles";
            return false;
        }
        return true;
    }

    bool VirtualShadowFrameRenderer::CreateBuffers(std::string& outError)
    {
        IRhiDevice& device = *m_device;
        const RhiBufferUsageFlags srvUsage = RhiBufferUsageFlags::ShaderResource | RhiBufferUsageFlags::Structured;
        const RhiBufferUsageFlags uavUsage = RhiBufferUsageFlags::UnorderedAccess | RhiBufferUsageFlags::Structured;
        const uint64_t entryBytes = static_cast<uint64_t>(m_settings.LevelCount()) * PAGES_PER_LEVEL * sizeof(uint32_t);
        const uint64_t poolSize = static_cast<uint64_t>(m_settings.poolPagesPerAxis) * PAGE_SIZE;
        const uint64_t poolBytes = poolSize * poolSize * sizeof(uint32_t);

        bool ok = true;
        for (RhiBufferHandle& slot : m_uploadRing)
        {
            slot = device.CreateRhiBuffer(MakeBufferDesc(kUploadBytes, 4 * sizeof(float), srvUsage,
                                                         RhiMemoryUsage::CpuToGpu, RhiResourceState::Common));
            ok &= slot.IsValid();
        }
        for (RhiBufferHandle& slot : m_readbackRing)
        {
            slot = device.CreateRhiBuffer(MakeBufferDesc(kCounterBytes, 0, RhiBufferUsageFlags::CopyDest,
                                                         RhiMemoryUsage::GpuToCpu, RhiResourceState::CopyDest));
            ok &= slot.IsValid();
        }
        m_levelConstants = device.CreateRhiBuffer(MakeBufferDesc(
            static_cast<uint64_t>(VSM_MAX_LEVELS) * kLevelConstantStride, 0, RhiBufferUsageFlags::Constant,
            RhiMemoryUsage::CpuToGpu, RhiResourceState::Common));
        m_flags = device.CreateRhiBuffer(MakeBufferDesc(entryBytes, sizeof(uint32_t), uavUsage, RhiMemoryUsage::GpuOnly,
                                                        RhiResourceState::UnorderedAccess));
        m_pageTable = device.CreateRhiBuffer(MakeBufferDesc(entryBytes, sizeof(uint32_t), uavUsage,
                                                            RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess));
        m_counters = device.CreateRhiBuffer(MakeBufferDesc(kCounterBytes, sizeof(uint32_t),
                                                           uavUsage | RhiBufferUsageFlags::CopySource,
                                                           RhiMemoryUsage::GpuOnly, RhiResourceState::UnorderedAccess));
        m_pool = device.CreateRhiBuffer(MakeBufferDesc(poolBytes, sizeof(uint32_t), uavUsage, RhiMemoryUsage::GpuOnly,
                                                       RhiResourceState::UnorderedAccess));
        ok &= m_levelConstants.IsValid() && m_flags.IsValid() && m_pageTable.IsValid() && m_counters.IsValid() &&
              m_pool.IsValid();
        if (!ok)
        {
            outError = "VirtualShadowFrameRenderer: failed to create buffers";
            return false;
        }

        std::vector<uint32_t> levelConstants(VSM_MAX_LEVELS * kLevelConstantStride / sizeof(uint32_t), 0u);
        for (uint32_t level = 0; level < VSM_MAX_LEVELS; ++level)
        {
            levelConstants[level * kLevelConstantStride / sizeof(uint32_t) + 0] = level;
            levelConstants[level * kLevelConstantStride / sizeof(uint32_t) + 1] = m_settings.poolPagesPerAxis;
        }
        if (!device.UpdateRhiBuffer(m_levelConstants, 0, levelConstants.data(),
                                    levelConstants.size() * sizeof(uint32_t)))
        {
            outError = "VirtualShadowFrameRenderer: failed to write the level constants";
            return false;
        }
        return true;
    }

    void VirtualShadowFrameRenderer::Shutdown()
    {
        m_pageBuilder.Shutdown();
        m_rasterizer.Shutdown();
        if (m_device == nullptr)
        {
            return;
        }
        m_device->WaitForRhiIdle();
        const auto destroy = [this](RhiBufferHandle& handle) {
            if (handle.IsValid())
            {
                m_device->DestroyRhiResource(handle);
            }
            handle = {};
        };
        for (RhiBufferHandle& slot : m_uploadRing)
        {
            destroy(slot);
        }
        for (RhiBufferHandle& slot : m_readbackRing)
        {
            destroy(slot);
        }
        destroy(m_levelConstants);
        destroy(m_flags);
        destroy(m_pageTable);
        destroy(m_counters);
        destroy(m_pool);
        m_computeLayout = {};
        m_clearPipeline = {};
        m_markScenePipeline = {};
        m_allocatePipeline = {};
        m_clearPoolPipeline = {};
        m_rasterLayout = {};
        m_rasterPipeline = {};
        m_status = {};
        m_device = nullptr;
    }

    void VirtualShadowFrameRenderer::ReadLaggedCounters()
    {
        if (m_status.frames < READ_LAG)
        {
            return;
        }
        uint32_t counters[VSM_COUNTER_COUNT] = {};
        const RhiBufferHandle slot = m_readbackRing[(m_status.frames - READ_LAG) % RING_SIZE];
        if (!m_device->ReadRhiBuffer(slot, 0, counters, kCounterBytes))
        {
            m_status.countersValid = false;
            return;
        }
        m_status.countersValid = true;
        m_status.geometryPixels = counters[0];
        m_status.outOfRangePixels = counters[1];
        m_status.requested = counters[2];
        m_status.mapped = counters[3];
        for (uint32_t level = 0; level < VSM_MAX_LEVELS; ++level)
        {
            m_status.levelRequested[level] = counters[4 + level];
        }
    }

    bool VirtualShadowFrameRenderer::Record(IRhiCommandEncoder& enc, const VirtualShadowFrameInput& input,
                                            const DrawCasters& drawCasters)
    {
        if (m_device == nullptr || input.sceneDepthSrv.ptr == 0 || !input.invViewProjection || !input.cameraPos ||
            !input.lightForward || input.width == 0 || input.height == 0 || !drawCasters)
        {
            return false;
        }
        const auto recordStart = Common::Performance::ScopedPerfTimer::Now();
        ReadLaggedCounters();

        VirtualShadowClipmap clipmap;
        clipmap.Build(m_settings, input.lightForward, input.cameraPos, input.pixelAngle);
        const std::vector<ClipmapLevel>& levels = clipmap.Levels();
        const uint32_t levelCount = static_cast<uint32_t>(levels.size());

        PageMarkingInput marking{};
        marking.width = input.width;
        marking.height = input.height;
        marking.invViewProjection = input.invViewProjection;
        marking.cameraPos = input.cameraPos;
        const VsmPageParamsGpu params = MakeVsmPageParams(marking, clipmap);
        const std::vector<float> levelData = MakeVsmLevelData(clipmap);
        const uint32_t ringIndex = static_cast<uint32_t>(m_status.frames % RING_SIZE);
        const RhiBufferHandle upload = m_uploadRing[ringIndex];
        if (!m_device->UpdateRhiBuffer(upload, 0, &params, sizeof(params)) ||
            !m_device->UpdateRhiBuffer(upload, kLevelDataOffset, levelData.data(), levelData.size() * sizeof(float)))
        {
            DebugLog("[VirtualShadow] upload failed\n");
            return false;
        }
        const RhiGpuAddress uploadGpu = m_device->GetRhiBufferGpuAddress(upload);
        const RhiGpuAddress flagsGpu = m_device->GetRhiBufferGpuAddress(m_flags);
        const RhiGpuAddress tableGpu = m_device->GetRhiBufferGpuAddress(m_pageTable);
        const RhiGpuAddress countersGpu = m_device->GetRhiBufferGpuAddress(m_counters);
        const RhiGpuAddress poolGpu = m_device->GetRhiBufferGpuAddress(m_pool);
        const RhiGpuAddress levelCbGpu = m_device->GetRhiBufferGpuAddress(m_levelConstants);
        if (uploadGpu == 0 || flagsGpu == 0 || tableGpu == 0 || countersGpu == 0 || poolGpu == 0 || levelCbGpu == 0)
        {
            DebugLog("[VirtualShadow] failed to resolve GPU addresses\n");
            return false;
        }

        enc.BeginDebugLabel("VirtualShadow.Frame");
        enc.SetComputePipelineLayout(m_computeLayout);
        enc.SetComputeShaderResourceView(COMPUTE_PARAMS, uploadGpu);
        enc.SetComputeShaderResourceView(COMPUTE_LEVELS, uploadGpu + kLevelDataOffset);
        enc.SetComputeUnorderedAccessView(COMPUTE_FLAGS, flagsGpu);
        enc.SetComputeUnorderedAccessView(COMPUTE_PAGE_TABLE, tableGpu);
        enc.SetComputeUnorderedAccessView(COMPUTE_COUNTERS, countersGpu);
        enc.SetComputeUnorderedAccessView(COMPUTE_POOL, poolGpu);
        enc.SetComputeDescriptorTable(COMPUTE_SCENE_DEPTH, { input.sceneDepthSrv.ptr });

        const RhiBufferHandle flagsAndCounters[] = { m_flags, m_counters };
        const RhiBufferHandle tableAndCounters[] = { m_pageTable, m_counters };
        const uint32_t entryCount = levelCount * PAGES_PER_LEVEL;
        // The previous frame's allocate and pixel shader read these; order them before this frame's clear.
        const RhiBufferHandle flagsAndTable[] = { m_flags, m_pageTable };
        enc.UavBarrier(flagsAndTable, 2);
        enc.SetComputePipeline(m_clearPipeline);
        enc.Dispatch({ (entryCount + kClearGroupSize - 1) / kClearGroupSize, 1, 1 });
        enc.UavBarrier(flagsAndCounters, 2);

        enc.SetComputePipeline(m_markScenePipeline);
        enc.Dispatch({ (input.width + kMarkGroupSize - 1) / kMarkGroupSize,
                       (input.height + kMarkGroupSize - 1) / kMarkGroupSize, 1 });
        enc.UavBarrier(flagsAndCounters, 2);

        enc.SetComputePipeline(m_allocatePipeline);
        enc.Dispatch({ 1, 1, 1 });
        enc.UavBarrier(tableAndCounters, 2);

        enc.SetComputePipeline(m_clearPoolPipeline);
        enc.Dispatch({ m_settings.PoolPageCount(), 1, 1 });
        enc.UavBarrier(&m_pool, 1);

        RhiResourceTransitionDesc toCopy{};
        toCopy.resource = m_counters;
        toCopy.before = RhiResourceState::UnorderedAccess;
        toCopy.after = RhiResourceState::CopySource;
        enc.TransitionResources(&toCopy, 1);
        RhiBufferCopyDesc copy{};
        copy.source = m_counters;
        copy.destination = m_readbackRing[ringIndex];
        copy.sizeInBytes = kCounterBytes;
        enc.CopyBuffer(copy);
        RhiResourceTransitionDesc toUav = toCopy;
        toUav.before = RhiResourceState::CopySource;
        toUav.after = RhiResourceState::UnorderedAccess;
        enc.TransitionResources(&toUav, 1);

        enc.SetRenderTargets(0, nullptr, nullptr);
        enc.SetGraphicsPipelineLayout(m_rasterLayout);
        enc.SetGraphicsPipeline(m_rasterPipeline);
        enc.SetGraphicsUnorderedAccessView(RASTER_PAGE_TABLE, tableGpu);
        enc.SetGraphicsUnorderedAccessView(RASTER_POOL, poolGpu);
        RhiViewport viewport{};
        viewport.width = static_cast<float>(VIRTUAL_SIZE);
        viewport.height = static_cast<float>(VIRTUAL_SIZE);
        const RhiRect scissor{ 0, 0, static_cast<int32_t>(VIRTUAL_SIZE), static_cast<int32_t>(VIRTUAL_SIZE) };
        enc.SetViewports(&viewport, 1);
        enc.SetScissors(&scissor, 1);
        enc.SetPrimitiveTopology(RhiPrimitiveTopology::TriangleList);
        // Only the levels between the finest and coarsest one requested READ_LAG frames ago, widened by one
        // on each side, are drawn: moving the camera shifts the requested levels to a neighbour first. A
        // jump further than that leaves the new level's pages cleared (depth 0, unshadowed) for up to
        // READ_LAG frames (V5's cached pages remove the lag). All levels until the counters are valid.
        uint32_t drawFirst = 0;
        uint32_t drawLast = levelCount - 1;
        if (m_status.countersValid)
        {
            uint32_t finest = levelCount;
            uint32_t coarsest = 0;
            for (uint32_t i = 0; i < levelCount; ++i)
            {
                if (m_status.levelRequested[i] != 0)
                {
                    finest = (std::min)(finest, i);
                    coarsest = i;
                }
            }
            drawFirst = finest == levelCount ? levelCount : (finest > 0 ? finest - 1 : 0);
            drawLast = (std::min)(coarsest + 1, levelCount - 1);
        }
        uint32_t levelsDrawn = 0;
        for (uint32_t i = drawFirst; i <= drawLast && i < levelCount; ++i)
        {
            enc.SetGraphicsConstantBufferView(RASTER_LEVEL_CB, levelCbGpu + static_cast<RhiGpuAddress>(i) * kLevelConstantStride);
            drawCasters(i, levels[i].viewProjection);
            ++levelsDrawn;
        }
        enc.UavBarrier(&m_pool, 1);
        enc.EndDebugLabel();

        ++m_status.frames;
        m_status.levelsDrawn = levelsDrawn;
        m_status.cpuRecordMs = Common::Performance::MillisecondsSince(recordStart);
        if (m_status.frames == 1 || m_status.frames % kStatusLogInterval == 0)
        {
            char line[192];
            std::snprintf(line, sizeof(line),
                          "[VirtualShadow] frame=%llu requested=%u mapped=%u pool=%u levelsDrawn=%u cpuRecordMs=%.2f\n",
                          static_cast<unsigned long long>(m_status.frames), m_status.requested, m_status.mapped,
                          m_settings.PoolPageCount(), levelsDrawn, m_status.cpuRecordMs);
            DebugLog(line);
        }
        return true;
    }

    std::string VirtualShadowFrameRenderer::DescribeStatus() const
    {
        const Status& s = m_status;
        const uint32_t pool = m_settings.PoolPageCount();
        std::ostringstream out;
        out << "frames=" << s.frames << " countersValid=" << (s.countersValid ? 1 : 0)
            << " levels=" << m_settings.LevelCount() << " firstLevel=" << m_settings.firstLevel
            << " requested=" << s.requested << " mapped=" << s.mapped << " poolPages=" << pool
            << " poolUsedPct=" << (pool > 0 ? (100.0 * s.mapped / pool) : 0.0)
            << " poolMB=" << (static_cast<uint64_t>(pool) * PAGE_SIZE * PAGE_SIZE * sizeof(uint32_t) >> 20)
            << " geometryPixels=" << s.geometryPixels << " outOfRangePixels=" << s.outOfRangePixels
            << " levelsDrawn=" << s.levelsDrawn << " cpuRecordMs=" << s.cpuRecordMs << " perLevel=";
        bool first = true;
        for (int i = 0; i < m_settings.LevelCount(); ++i)
        {
            if (s.levelRequested[i] == 0)
            {
                continue;
            }
            out << (first ? "" : ",") << (m_settings.firstLevel + i) << ":" << s.levelRequested[i];
            first = false;
        }
        if (first)
        {
            out << "none";
        }
        return out.str();
    }
}
