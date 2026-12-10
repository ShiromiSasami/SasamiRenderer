#define NOMINMAX
#include "Renderer/VirtualGeometry/ClusterDrawSubmitter.h"

#include "d3dx12.h"
import Sasami.Common;
#include "Renderer/Culling/Frustum.h"
#include "Renderer/Profiling/GpuTimestampProfiler.h"
#include "Renderer/Resources/RenderPipelineStateCache.h"
#include "Renderer/Scene/MaterialConstants.h"
#include "Renderer/VirtualGeometry/ClusterHzb.h"

#include <cstring>
#include <string>

namespace SasamiEngine::inline Renderer
{
    namespace
    {
        // CameraCB extra3..extra5 as MeshShader_Common.hlsli reads them (g_toonFace*). The map
        // index is a uint in HLSL, so its bit pattern is copied rather than converted.
        void PackToonFaceExtras(const ClusterToonFaceShadow& face, float out[3][4])
        {
            out[0][0] = face.toLight[0];
            out[0][1] = face.toLight[1];
            out[0][2] = face.toLight[2];
            out[0][3] = face.enabled ? 1.0f : 0.0f;
            out[1][0] = face.forward[0];
            out[1][1] = face.forward[1];
            out[1][2] = face.forward[2];
            out[1][3] = face.softness;
            out[2][0] = face.right[0];
            out[2][1] = face.right[1];
            out[2][2] = face.right[2];
            std::memcpy(&out[2][3], &face.mapSrvIndex, sizeof(uint32_t));
        }

        // Root [3]: b1, 36 dwords. Mirrors the HLSL DrawCBData layout exactly.
        struct DrawCBData
        {
            float model[16];
            float inverseModel[16];
            uint32_t clusterOffset;
            uint32_t clusterCount;
            uint32_t groupOffset;
            uint32_t coneCull;  // 1 = the AS drops back-facing clusters (MeshShader_AS.hlsl)
        };
        static_assert(sizeof(DrawCBData) == 36 * sizeof(uint32_t));

        // Shared by Draw and DrawShadow: pipeline/root-signature binding, the optional
        // descriptor heap and viewport/scissor, and the root SRVs [0]/[9]/[10] carrying the
        // cluster/triangle/group description buffers, which are identical for every draw in
        // a pass. Viewport/scissor are left untouched when null (the shadow pass sets its own
        // cascade viewport/scissor before invoking DrawShadow).
        void BindClusterPass(IRhiCommandEncoder& encoder,
                              CommandList& cmdList,
                              RootSignature& rootSig,
                              PipelineState& pso,
                              DescriptorHeap* srvHeap,
                              const Viewport* viewport,
                              const Rect* scissorRect,
                              const ClusterDagGpuBuffer& clusterBuffer)
        {
            encoder.SetGraphicsPipelineLayout(RenderPipelineStateCache::MakeLayoutHandle(rootSig));
            encoder.SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pso));
            if (srvHeap) {
                encoder.SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(*srvHeap));
            }
            if (viewport) {
                encoder.SetViewports(reinterpret_cast<const RhiViewport*>(viewport), 1);
            }
            if (scissorRect) {
                encoder.SetScissors(reinterpret_cast<const RhiRect*>(scissorRect), 1);
            }

            cmdList.SetGraphicsRootShaderResourceView(0, clusterBuffer.GetClusterDescGpuVA());
            cmdList.SetGraphicsRootShaderResourceView(9, clusterBuffer.GetClusterTriangleGpuVA());
            cmdList.SetGraphicsRootShaderResourceView(10, clusterBuffer.GetGroupDescGpuVA());
        }

        // Shared by Draw and DrawShadow: per-item vertex/cluster-vertex root SRVs [1]/[2], the
        // per-draw model/inverseModel/cluster-range root constants [3], and the DispatchMesh
        // call itself (one amplification-shader threadgroup per 64 clusters).
        void DispatchItemClusters(CommandList& cmdList,
                                   ID3D12GraphicsCommandList6& cmdList6,
                                   const ClusterDagGpuBuffer& clusterBuffer,
                                   D3D12_GPU_VIRTUAL_ADDRESS vertexBufferVA,
                                   const float model[16],
                                   const float inverseModel[16],
                                   const ClusterDagGpuBuffer::MeshRange& meshRange,
                                   bool coneCull)
        {
            // The mesh shader reads the mesh vertex buffer as a StructuredBuffer through root SRV t1;
            // MeshBuffer resolves the address from its RHI handle (the legacy view is 0 there).
            cmdList.SetGraphicsRootShaderResourceView(1, vertexBufferVA);
            cmdList.SetGraphicsRootShaderResourceView(2, clusterBuffer.GetClusterVertexGpuVA());

            DrawCBData drawCb{};
            std::memcpy(drawCb.model, model, sizeof(drawCb.model));
            std::memcpy(drawCb.inverseModel, inverseModel, sizeof(drawCb.inverseModel));
            drawCb.clusterOffset = meshRange.clusterOffset;
            drawCb.clusterCount = meshRange.clusterCount;
            drawCb.groupOffset = meshRange.groupOffset;
            drawCb.coneCull = coneCull ? 1u : 0u;
            cmdList6.SetGraphicsRoot32BitConstants(3, 36, &drawCb, 0);

            const UINT threadGroupCount = (meshRange.clusterCount + 63u) / 64u;
            cmdList6.DispatchMesh(threadGroupCount, 1, 1);
        }

        // Shared by Draw and DrawMainIndirect: the camera-derived values the main view feeds
        // to both the CameraCB and the LOD test.
        struct MainViewCamera
        {
            const float* camPos;
            const float* proj;
            float projScale; // projection scale in pixels: proj[5] * 0.5 * viewport height
            float nearClip;
        };

        MainViewCamera ComputeMainViewCamera(const CameraState& camera, const Viewport* viewport)
        {
            MainViewCamera result{};
            result.camPos = camera.GetPos();
            result.proj = camera.GetProj();
            const float viewportHeight = viewport ? viewport->Height : 0.0f;
            result.projScale = result.proj[5] * 0.5f * viewportHeight;
            result.nearClip = camera.GetNearClip();
            return result;
        }

        // Shared by Draw and DrawPhongTessellation: the per-item material CB (root [5]) in the
        // MaterialConstants layout of the VS OpaqueGBuffer loop, and the texture tables [6][7][8][11][12].
        void BindItemMaterial(const ClusterDrawInputs& in, const SceneSubmitter::DrawItem& item)
        {
            const MaterialConstants mc = PackMaterialConstants(item, in.effectiveAoMode);
            const RhiGpuAddress materialCbGpu = in.frameConstants->PushCameraCB(
                item.model /* mvp unused by PS */, item.model,
                mc.extra[0], mc.extra[1], mc.extra[2], mc.extra[3], mc.extra[4], mc.extra[5], mc.extra[6]);
            if (materialCbGpu != 0) {
                in.encoder->SetGraphicsConstantBufferView(5, materialCbGpu);
            }

            if (item.texture) {
                in.encoder->SetGraphicsDescriptorTable(6, { item.texture->srv.ptr });
            } else if (in.defaultAlbedo) {
                in.encoder->SetGraphicsDescriptorTable(6, { in.defaultAlbedo->srv.ptr });
            } else {
                in.encoder->SetGraphicsDescriptorTable(6, { in.nullTextureSrv.ptr });
            }

            if (item.occlusionTexture) {
                in.encoder->SetGraphicsDescriptorTable(7, { item.occlusionTexture->srv.ptr });
            } else if (in.defaultOcclusion) {
                in.encoder->SetGraphicsDescriptorTable(7, { in.defaultOcclusion->srv.ptr });
            } else {
                in.encoder->SetGraphicsDescriptorTable(7, { in.nullTextureSrv.ptr });
            }

            if (item.normalTexture) {
                in.encoder->SetGraphicsDescriptorTable(8, { item.normalTexture->srv.ptr });
            } else if (in.defaultNormal) {
                in.encoder->SetGraphicsDescriptorTable(8, { in.defaultNormal->srv.ptr });
            } else {
                in.encoder->SetGraphicsDescriptorTable(8, { in.nullTextureSrv.ptr });
            }

            if (item.emissiveTexture) {
                in.encoder->SetGraphicsDescriptorTable(11, { item.emissiveTexture->srv.ptr });
            } else if (in.defaultEmissive) {
                in.encoder->SetGraphicsDescriptorTable(11, { in.defaultEmissive->srv.ptr });
            } else {
                in.encoder->SetGraphicsDescriptorTable(11, { in.nullTextureSrv.ptr });
            }
            // Same fallback chain as the VS path's face-map slot (RendererDrawCallbacks.cpp).
            if (in.toonFace.mapSrv.ptr != 0) {
                in.encoder->SetGraphicsDescriptorTable(12, { in.toonFace.mapSrv.ptr });
            } else if (in.defaultEmissive) {
                in.encoder->SetGraphicsDescriptorTable(12, { in.defaultEmissive->srv.ptr });
            } else {
                in.encoder->SetGraphicsDescriptorTable(12, { in.nullTextureSrv.ptr });
            }
        }

        // Degenerate (near-singular) model matrix: fall back to the model matrix itself rather than
        // propagate garbage into the normal-transform math downstream.
        void InverseModelOrSelf(const float model[16], float inverseModel[16])
        {
            if (!Common::Math::Invert4x4(model, inverseModel)) {
                std::memcpy(inverseModel, model, 16 * sizeof(float));
            }
        }
    }

    ClusterDrawStats ClusterDrawSubmitter::Draw(const ClusterDrawInputs& in)
    {
        ClusterDrawStats stats{};

        if (!in.encoder || !in.cmdList || !in.pipelineStateCache || !in.frameConstants ||
            !in.camera || !in.drawItems || !in.meshBuffer || !in.clusterBuffer) {
            return stats;
        }

        // render.vgraster cpu|compute: ClusterVertexRaster selects the clusters and ClusterVertex_VS
        // draws them; the material / texture / camera bindings below are shared with the AS/MS path.
        const bool vertexPath = in.rasterMode != ClusterRasterMode::MeshShader;
        if (!in.clusterBuffer->IsValid() || (vertexPath && (!in.vertexRaster || !in.vertexRaster->IsValid()))) {
            return stats;
        }
        PipelineState& pso = in.pipelineStateCache->GetMeshShaderPipelineState();
        RootSignature& rootSig = in.pipelineStateCache->GetMeshShaderRootSignature();
        if (!vertexPath && (!pso.Get() || !rootSig.Get())) {
            return stats;
        }

        ComPtr<ID3D12GraphicsCommandList6> cmdList6;
        if (!vertexPath) {
            const HRESULT hr = in.cmdList->Get()->QueryInterface(IID_PPV_ARGS(&cmdList6));
            if (FAILED(hr) || !cmdList6) {
                static bool loggedOnce = false;
                if (!loggedOnce) {
                    DebugLog("ClusterDrawSubmitter::Draw: ID3D12GraphicsCommandList6 not available.\n");
                    loggedOnce = true;
                }
                return stats;
            }
        }

        // `render.cull gbuffer=`: back = back-cull PSO + cone cull for every item; material = cull-none
        // PSO + cone cull for single-sided items only; none / front = no cone cull.
        const RasterCullSelection gbufferCull = in.pipelineStateCache->GetGBufferCull();
        const bool coneCullAll = gbufferCull == RasterCullSelection::Back;
        const bool coneCullSingleSided = gbufferCull == RasterCullSelection::Material;

        const MainViewCamera view = ComputeMainViewCamera(*in.camera, in.viewport);
        const float* camPos = view.camPos;
        const float extra0[4] = { camPos[0], camPos[1], camPos[2], in.lodThresholdPx };
        // extra1.w is g_clusterDebugMode in MeshShader_Common.hlsli. Only the main view feeds it:
        // the shadow passes bind no pixel shader, so the value is unused there.
        const float extra1[4] = { view.projScale, view.nearClip, 0.0f,
                                  static_cast<float>(in.debugMode) };
        const float extra2[4] = { 0.0f, 0.0f, 0.0f, 0.0f }; // PushCameraCB needs extra0..extra2 at minimum
        float faceExtra[3][4];
        PackToonFaceExtras(in.toonFace, faceExtra);

        // Same frustum-cull rule as the VS OpaqueGBuffer loop: items without world bounds are
        // always kept (a false negative would make geometry vanish), transparent items are
        // skipped entirely (the cluster path only replaces the static opaque draw).
        const Culling::FrustumPlanes cameraFrustum = Culling::ExtractFrustumPlanes(in.camera->GetPV());
        struct DrawEntry
        {
            const SceneSubmitter::DrawItem* item;
            const ClusterDagGpuBuffer::MeshRange* meshRange;
            D3D12_GPU_VIRTUAL_ADDRESS vertexBufferVA;
            bool coneCull;
        };
        std::vector<DrawEntry> drawList;
        drawList.reserve(in.drawItems->size());
        const size_t meshRangeCount = in.clusterBuffer->GetMeshRangeCount();
        for (const auto& item : *in.drawItems) {
            if (item.transparent) {
                continue;
            }
            ++stats.itemsConsidered;
            if (item.hasWorldBounds &&
                !Culling::IsAabbVisible(cameraFrustum, item.worldBoundsMin, item.worldBoundsMax)) {
                continue;
            }
            if (item.meshIndex >= meshRangeCount) {
                continue;
            }
            const ClusterDagGpuBuffer::MeshRange& meshRange = in.clusterBuffer->GetMeshRange(item.meshIndex);
            if (meshRange.clusterCount == 0) {
                continue;
            }
            // The mesh shader reads the mesh vertex buffer as a StructuredBuffer through root SRV t1;
            // MeshBuffer resolves the address from its RHI handle (the legacy view is 0 there).
            const D3D12_GPU_VIRTUAL_ADDRESS vertexBufferVA = in.meshBuffer->GetVertexBufferGpuVA(item.meshIndex);
            if (vertexBufferVA == 0) {
                continue;
            }
            drawList.push_back({ &item, &meshRange, vertexBufferVA,
                                 coneCullAll || (coneCullSingleSided && !IsTwoSidedMaterial(item.material)) });
        }

        std::vector<ClusterVertexRaster::Selection> selection;
        if (vertexPath) {
            if (drawList.empty()) {
                return stats;
            }
            // Selection first: the compute mode records its dispatch, which replaces the pipeline.
            std::vector<ClusterVertexItem> selectItems;
            selectItems.reserve(drawList.size());
            for (const DrawEntry& entry : drawList) {
                selectItems.push_back({ entry.item->model, entry.meshRange->clusterOffset,
                                        entry.meshRange->clusterCount, entry.coneCull });
            }
            ClusterVertexView selectView{};
            selectView.viewProjection = in.camera->GetPV();
            std::memcpy(selectView.cameraPos, camPos, sizeof(selectView.cameraPos));
            selectView.lodThresholdPx = in.lodThresholdPx;
            selectView.projScale = view.projScale;
            selectView.zNear = view.nearClip;
            const uint32_t cullVariant = gbufferCull == RasterCullSelection::Back ? 1u
                                       : gbufferCull == RasterCullSelection::Front ? 2u : 0u;
            if (!in.vertexRaster->Select(in.rasterMode, *in.cmdList, in.frameIndex, in.frameFenceValue,
                                         *in.clusterBuffer, selectView, selectItems, selection) ||
                !in.vertexRaster->BindGraphics(*in.cmdList, cullVariant)) {
                return stats;
            }
            if (in.srvHeap) {
                in.encoder->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(*in.srvHeap));
            }
            if (in.viewport) {
                in.encoder->SetViewports(reinterpret_cast<const RhiViewport*>(in.viewport), 1);
            }
            if (in.scissorRect) {
                in.encoder->SetScissors(reinterpret_cast<const RhiRect*>(in.scissorRect), 1);
            }
            in.cmdList->SetGraphicsRootShaderResourceView(0, in.clusterBuffer->GetClusterDescGpuVA());
            in.cmdList->SetGraphicsRootShaderResourceView(9, in.clusterBuffer->GetClusterTriangleGpuVA());
            in.cmdList->SetGraphicsRootShaderResourceView(10, in.clusterBuffer->GetGroupDescGpuVA());
        } else {
            BindClusterPass(*in.encoder, *in.cmdList, rootSig, pso, in.srvHeap, in.viewport, in.scissorRect, *in.clusterBuffer);
        }

        // One shared camera CB slot (root [4]) for the whole draw list; extra0/extra1 match the
        // CameraCB layout the amplification shader's CameraCBData expects (see MS_Meshlet/AS_Meshlet).
        const RhiGpuAddress cameraCbGpu = in.frameConstants->PushCameraCB(
            in.camera->GetPV(), in.camera->GetProj(), extra0, extra1, extra2,
            faceExtra[0], faceExtra[1], faceExtra[2]);
        if (cameraCbGpu != 0) {
            in.encoder->SetGraphicsConstantBufferView(4, cameraCbGpu);
        }

        for (size_t drawIndex = 0; drawIndex < drawList.size(); ++drawIndex) {
            const DrawEntry& entry = drawList[drawIndex];
            const auto& item = *entry.item;
            const ClusterDagGpuBuffer::MeshRange& meshRange = *entry.meshRange;
            const D3D12_GPU_VIRTUAL_ADDRESS vertexBufferVA = entry.vertexBufferVA;
            // CPU mode knows the visible count already: skip the material binding of empty items.
            if (vertexPath && in.rasterMode == ClusterRasterMode::Cpu && selection[drawIndex].visibleCount == 0u) {
                continue;
            }

            BindItemMaterial(in, item);

            float inverseModel[16];
            InverseModelOrSelf(item.model, inverseModel);
            if (vertexPath) {
                in.cmdList->SetGraphicsRootShaderResourceView(1, vertexBufferVA);
                in.cmdList->SetGraphicsRootShaderResourceView(2, in.clusterBuffer->GetClusterVertexGpuVA());
                DrawCBData drawCb{};
                std::memcpy(drawCb.model, item.model, sizeof(drawCb.model));
                std::memcpy(drawCb.inverseModel, inverseModel, sizeof(drawCb.inverseModel));
                drawCb.clusterOffset = selection[drawIndex].visibleBase; // ClusterVertex_VS: first entry in t10
                drawCb.clusterCount = meshRange.clusterCount;
                drawCb.groupOffset = meshRange.groupOffset;
                drawCb.coneCull = entry.coneCull ? 1u : 0u;
                (*in.cmdList)->SetGraphicsRoot32BitConstants(3, 36, &drawCb, 0);
                in.vertexRaster->DrawItem(*in.cmdList, static_cast<uint32_t>(drawIndex), selection[drawIndex]);
                stats.clustersDispatched += in.rasterMode == ClusterRasterMode::Cpu ? selection[drawIndex].visibleCount
                                                                                   : meshRange.clusterCount;
            } else {
                DispatchItemClusters(*in.cmdList, *cmdList6.Get(), *in.clusterBuffer, vertexBufferVA,
                                      item.model, inverseModel, meshRange, entry.coneCull);
                stats.clustersDispatched += meshRange.clusterCount;
            }
            ++stats.itemsDrawn;
        }

        return stats;
    }

    bool ClusterDrawSubmitter::DrawProcedural(const ClusterDrawInputs& in, uint32_t tilesPerSide, float tileSize)
    {
        if (!in.encoder || !in.cmdList || !in.pipelineStateCache || !in.frameConstants || !in.camera ||
            tilesPerSide == 0u) {
            return false;
        }
        PipelineState& pso = in.pipelineStateCache->GetProceduralMeshletPipelineState();
        RootSignature& rootSig = in.pipelineStateCache->GetMeshShaderRootSignature();
        if (!pso.Get() || !rootSig.Get()) {
            static bool loggedOnce = false;
            if (!loggedOnce) {
                DebugLog("ClusterDrawSubmitter::DrawProcedural: ProceduralMeshlet PSO not available.\n");
                loggedOnce = true;
            }
            return false;
        }
        ComPtr<ID3D12GraphicsCommandList6> cmdList6;
        if (FAILED(in.cmdList->Get()->QueryInterface(IID_PPV_ARGS(&cmdList6))) || !cmdList6) {
            return false;
        }

        in.encoder->SetGraphicsPipelineLayout(RenderPipelineStateCache::MakeLayoutHandle(rootSig));
        in.encoder->SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pso));
        if (in.srvHeap) {
            in.encoder->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(*in.srvHeap));
        }
        if (in.viewport) {
            in.encoder->SetViewports(reinterpret_cast<const RhiViewport*>(in.viewport), 1);
        }
        if (in.scissorRect) {
            in.encoder->SetScissors(reinterpret_cast<const RhiRect*>(in.scissorRect), 1);
        }

        // Same CameraCB as Draw, without the toon face frame (the terrain material is Standard).
        const MainViewCamera view = ComputeMainViewCamera(*in.camera, in.viewport);
        const float extra0[4] = { view.camPos[0], view.camPos[1], view.camPos[2], in.lodThresholdPx };
        const float extra1[4] = { view.projScale, view.nearClip, 0.0f, static_cast<float>(in.debugMode) };
        const float extra2[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        const RhiGpuAddress cameraCbGpu = in.frameConstants->PushCameraCB(
            in.camera->GetPV(), in.camera->GetProj(), extra0, extra1, extra2);
        if (cameraCbGpu == 0) {
            return false;
        }
        in.encoder->SetGraphicsConstantBufferView(4, cameraCbGpu);
        // The procedural AS/MS read no buffers. Root SRVs [0]/[1]/[2]/[9]/[10] still get a valid
        // address so no root argument of the signature is left unset; the shaders never access it.
        for (const UINT rootIndex : { 0u, 1u, 2u, 9u, 10u }) {
            in.cmdList->SetGraphicsRootShaderResourceView(rootIndex, cameraCbGpu);
        }

        SceneSubmitter::DrawItem terrain{};
        terrain.material.roughness = 0.9f; // base colour comes from the MS vertex colour
        const MaterialConstants mc = PackMaterialConstants(terrain, in.effectiveAoMode);
        const RhiGpuAddress materialCbGpu = in.frameConstants->PushCameraCB(
            terrain.model, terrain.model,
            mc.extra[0], mc.extra[1], mc.extra[2], mc.extra[3], mc.extra[4], mc.extra[5], mc.extra[6]);
        if (materialCbGpu == 0) {
            return false; // the GBuffer PS reads b2; never dispatch with it unset
        }
        in.encoder->SetGraphicsConstantBufferView(5, materialCbGpu);
        const auto bindTexture = [&in](uint32_t rootIndex, const Texture* fallback) {
            in.encoder->SetGraphicsDescriptorTable(rootIndex, { fallback ? fallback->srv.ptr : in.nullTextureSrv.ptr });
        };
        bindTexture(6, in.defaultAlbedo);
        bindTexture(7, in.defaultOcclusion);
        bindTexture(8, in.defaultNormal);
        bindTexture(11, in.defaultEmissive);
        bindTexture(12, in.defaultEmissive); // face-shadow slot, unused by a Standard material

        // Local units are tiles (ProceduralMeshlet_Common.hlsli): scale by tileSize and centre the grid.
        const float half = 0.5f * static_cast<float>(tilesPerSide) * tileSize;
        DrawCBData drawCb{};
        Common::Math::Identity4x4(drawCb.model);
        drawCb.model[0] = tileSize;
        drawCb.model[5] = tileSize;
        drawCb.model[10] = tileSize;
        drawCb.model[12] = -half;
        drawCb.model[14] = -half;
        Common::Math::Invert4x4(drawCb.model, drawCb.inverseModel);
        drawCb.clusterCount = tilesPerSide * tilesPerSide; // AS threads, one per tile
        drawCb.groupOffset = tilesPerSide;
        cmdList6->SetGraphicsRoot32BitConstants(3, 36, &drawCb, 0);

        cmdList6->DispatchMesh((drawCb.clusterCount + 63u) / 64u, 1, 1);
        return true;
    }

    bool ClusterDrawSubmitter::DrawPhongTessellation(const ClusterDrawInputs& in, bool dynamicVerticesOnly)
    {
        if (!in.encoder || !in.cmdList || !in.pipelineStateCache || !in.frameConstants || !in.camera ||
            !in.drawItems || !in.meshBuffer) {
            return false;
        }
        PipelineState& pso = in.pipelineStateCache->GetPhongTessMeshletPipelineState();
        RootSignature& rootSig = in.pipelineStateCache->GetMeshShaderRootSignature();
        if (!pso.Get() || !rootSig.Get()) {
            static bool loggedOnce = false;
            if (!loggedOnce) {
                DebugLog("ClusterDrawSubmitter::DrawPhongTessellation: PhongTessMeshlet PSO not available, using HS/DS.\n");
                loggedOnce = true;
            }
            return false;
        }
        ComPtr<ID3D12GraphicsCommandList6> cmdList6;
        if (FAILED(in.cmdList->Get()->QueryInterface(IID_PPV_ARGS(&cmdList6))) || !cmdList6) {
            return false;
        }

        // Same items as the HS/DS GBuffer loop (RendererDrawCallbacks.cpp drawItems): opaque, and only
        // dynamic-vertex items while the cluster path owns the static ones.
        const auto& meshItems = in.meshBuffer->Items();
        const auto isCandidate = [&](const SceneSubmitter::DrawItem& item) {
            return !item.transparent && (!dynamicVerticesOnly || item.dynamicVertices) &&
                   item.meshIndex < meshItems.size();
        };
        // The HS/DS fallback covers the whole pass, so an item this path cannot draw (GPU indirect
        // arguments, vertices without indices, or more triangles than one DispatchMesh row of 65535
        // groups) sends every item back to HS/DS rather than dropping it from the GBuffer. Checked before
        // frustum culling so the path does not flip as the camera turns.
        constexpr uint32_t kMaxTriangles = 65535u * 64u;
        for (const auto& item : *in.drawItems) {
            if (!isCandidate(item)) {
                continue;
            }
            const MeshBuffer::GPUItem& gpuItem = meshItems[item.meshIndex];
            const bool unindexed = gpuItem.indexCount == 0u && gpuItem.vertexCount > 0u;
            if (gpuItem.indirectArgs.IsValid() || unindexed || gpuItem.indexCount / 3u > kMaxTriangles) {
                static bool loggedOnce = false;
                if (!loggedOnce) {
                    DebugLog("ClusterDrawSubmitter::DrawPhongTessellation: an item has indirect args, no indices "
                             "or too many triangles; PhongTessMeshlet not used, using HS/DS.\n");
                    loggedOnce = true;
                }
                return false;
            }
        }

        in.encoder->SetGraphicsPipelineLayout(RenderPipelineStateCache::MakeLayoutHandle(rootSig));
        in.encoder->SetGraphicsPipeline(RenderPipelineStateCache::MakePipelineHandle(pso));
        if (in.srvHeap) {
            in.encoder->SetDescriptorHeap(RenderPipelineStateCache::MakeDescriptorHeapHandle(*in.srvHeap));
        }
        if (in.viewport) {
            in.encoder->SetViewports(reinterpret_cast<const RhiViewport*>(in.viewport), 1);
        }
        if (in.scissorRect) {
            in.encoder->SetScissors(reinterpret_cast<const RhiRect*>(in.scissorRect), 1);
        }

        // Same CameraCB as Draw; the AS/MS only read g_viewProj, the PS the debug mode and face frame.
        const MainViewCamera view = ComputeMainViewCamera(*in.camera, in.viewport);
        const float extra0[4] = { view.camPos[0], view.camPos[1], view.camPos[2], in.lodThresholdPx };
        const float extra1[4] = { view.projScale, view.nearClip, 0.0f, static_cast<float>(in.debugMode) };
        const float extra2[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        float faceExtra[3][4];
        PackToonFaceExtras(in.toonFace, faceExtra);
        const RhiGpuAddress cameraCbGpu = in.frameConstants->PushCameraCB(
            in.camera->GetPV(), in.camera->GetProj(), extra0, extra1, extra2,
            faceExtra[0], faceExtra[1], faceExtra[2]);
        if (cameraCbGpu == 0) {
            return false;
        }
        in.encoder->SetGraphicsConstantBufferView(4, cameraCbGpu);
        // PhongTessMeshlet_AS/MS read only t1 (vertices) and t2 (indices). The other root SRVs get a
        // valid address so no root argument of the signature is left unset; the shaders never access it.
        for (const UINT rootIndex : { 0u, 9u, 10u }) {
            in.cmdList->SetGraphicsRootShaderResourceView(rootIndex, cameraCbGpu);
        }

        const Culling::FrustumPlanes cameraFrustum = Culling::ExtractFrustumPlanes(in.camera->GetPV());
        for (const auto& item : *in.drawItems) {
            if (!isCandidate(item)) {
                continue;
            }
            if (item.hasWorldBounds &&
                !Culling::IsAabbVisible(cameraFrustum, item.worldBoundsMin, item.worldBoundsMax)) {
                continue;
            }
            const uint32_t triangleCount = meshItems[item.meshIndex].indexCount / 3u;
            if (triangleCount == 0u) {
                continue;
            }
            const D3D12_GPU_VIRTUAL_ADDRESS vertexBufferVA = in.meshBuffer->GetVertexBufferGpuVA(item.meshIndex);
            const D3D12_GPU_VIRTUAL_ADDRESS indexBufferVA = in.meshBuffer->GetIndexBufferGpuVA(item.meshIndex);
            if (vertexBufferVA == 0 || indexBufferVA == 0) {
                continue;
            }

            BindItemMaterial(in, item);
            in.cmdList->SetGraphicsRootShaderResourceView(1, vertexBufferVA);
            in.cmdList->SetGraphicsRootShaderResourceView(2, indexBufferVA);

            DrawCBData drawCb{};
            std::memcpy(drawCb.model, item.model, sizeof(drawCb.model));
            InverseModelOrSelf(item.model, drawCb.inverseModel);
            drawCb.clusterCount = triangleCount; // AS threads, one per input triangle
            cmdList6->SetGraphicsRoot32BitConstants(3, 36, &drawCb, 0);
            cmdList6->DispatchMesh((triangleCount + 63u) / 64u, 1, 1);
        }
        return true;
    }

    ClusterDrawStats ClusterDrawSubmitter::DrawShadow(const ClusterShadowDrawInputs& in)
    {
        ClusterDrawStats stats{};

        if (!in.encoder || !in.cmdList || !in.pipelineStateCache || !in.frameConstants ||
            !in.drawItems || !in.meshBuffer || !in.clusterBuffer || !in.lightViewProjection) {
            return stats;
        }

        PipelineState& pso = in.pipelineStateCache->GetMeshShaderShadowPipelineState();
        RootSignature& rootSig = in.pipelineStateCache->GetMeshShaderRootSignature();
        if (!pso.Get() || !rootSig.Get() || !in.clusterBuffer->IsValid()) {
            return stats;
        }

        ComPtr<ID3D12GraphicsCommandList6> cmdList6;
        const HRESULT hr = in.cmdList->Get()->QueryInterface(IID_PPV_ARGS(&cmdList6));
        if (FAILED(hr) || !cmdList6) {
            static bool loggedOnce = false;
            if (!loggedOnce) {
                DebugLog("ClusterDrawSubmitter::DrawShadow: ID3D12GraphicsCommandList6 not available.\n");
                loggedOnce = true;
            }
            return stats;
        }

        // No descriptor heap or texture tables needed for a depth-only pass, and the caller has
        // already set the cascade's viewport/scissor, so both are left untouched here.
        BindClusterPass(*in.encoder, *in.cmdList, rootSig, pso, nullptr, nullptr, nullptr, *in.clusterBuffer);

        // extra1 mirrors the orthographic branch of the shared CameraCBData layout: x = texels
        // per world unit, z = orthographic flag. world (the model slot of the shared CB) is
        // unused by the shadow AS/MS and passed as identity for clarity.
        float identity[16];
        Common::Math::Identity4x4(identity);
        const float extra0[4] = { 0.0f, 0.0f, 0.0f, in.lodThresholdPx };
        const float extra1[4] = { in.texelsPerWorldUnit, 0.0f, 1.0f, 0.0f };
        const float extra2[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        const RhiGpuAddress cameraCbGpu = in.frameConstants->PushCameraCB(
            in.lightViewProjection, identity, extra0, extra1, extra2);
        if (cameraCbGpu != 0) {
            in.encoder->SetGraphicsConstantBufferView(4, cameraCbGpu);
        }

        // Same per-cascade cull rule as drawShadowItems (RendererFrameGraph.cpp): the near plane
        // is ignored because an object between the light and the cascade box still casts a
        // shadow into it, and transparent items are skipped (this path only replaces the static
        // opaque shadow draw).
        const Culling::FrustumPlanes cascadeFrustum = Culling::ExtractFrustumPlanes(in.lightViewProjection);
        std::vector<const SceneSubmitter::DrawItem*> drawList;
        drawList.reserve(in.drawItems->size());
        for (const auto& item : *in.drawItems) {
            if (item.transparent) {
                continue;
            }
            ++stats.itemsConsidered;
            if (item.hasWorldBounds &&
                !Culling::IsAabbVisibleIgnoringNearPlane(cascadeFrustum, item.worldBoundsMin, item.worldBoundsMax)) {
                continue;
            }
            drawList.push_back(&item);
        }

        const size_t meshRangeCount = in.clusterBuffer->GetMeshRangeCount();

        for (const SceneSubmitter::DrawItem* drawItem : drawList) {
            const auto& item = *drawItem;

            if (item.meshIndex >= meshRangeCount) {
                continue;
            }
            const ClusterDagGpuBuffer::MeshRange& meshRange = in.clusterBuffer->GetMeshRange(item.meshIndex);
            if (meshRange.clusterCount == 0) {
                continue;
            }
            const D3D12_GPU_VIRTUAL_ADDRESS vertexBufferVA = in.meshBuffer->GetVertexBufferGpuVA(item.meshIndex);
            if (vertexBufferVA == 0) {
                continue;
            }

            // The shadow AS/MS never reads the inverse-model matrix (no normal transform in a
            // depth-only pass), so the model matrix is passed again here to skip the Invert4x4
            // call the colour path needs.
            DispatchItemClusters(*in.cmdList, *cmdList6.Get(), *in.clusterBuffer, vertexBufferVA,
                                  item.model, item.model, meshRange, false);

            ++stats.itemsDrawn;
            stats.clustersDispatched += meshRange.clusterCount;
        }

        return stats;
    }

    ClusterDrawStats ClusterDrawSubmitter::DrawShadowIndirect(const ClusterShadowIndirectInputs& in)
    {
        ClusterDrawStats stats{};

        if (!in.cmdList || !in.pipelineStateCache || !in.frameConstants ||
            !in.culling || !in.instances || !in.clusterBuffer || !in.lightViewProjection) {
            return stats;
        }
        if (!in.culling->IsValid() || !in.instances->IsValid() || in.instances->GetInstanceCount() == 0 ||
            !in.clusterBuffer->IsValid()) {
            return stats;
        }
        if (in.pageOffsetTableVA == 0 || in.pagePoolVA == 0) {
            return stats;
        }

        RootSignature& rootSig = in.pipelineStateCache->GetClusterIndirectRootSignature();
        PipelineState& pso = in.pipelineStateCache->GetClusterIndirectShadowPipelineState();
        if (!rootSig.Get() || !pso.Get()) {
            return stats;
        }

        ComPtr<ID3D12GraphicsCommandList6> cmdList6;
        const HRESULT hr = in.cmdList->Get()->QueryInterface(IID_PPV_ARGS(&cmdList6));
        if (FAILED(hr) || !cmdList6) {
            static bool loggedOnce = false;
            if (!loggedOnce) {
                DebugLog("ClusterDrawSubmitter::DrawShadowIndirect: ID3D12GraphicsCommandList6 not available.\n");
                loggedOnce = true;
            }
            return stats;
        }

        // Same CameraCB layout as DrawShadow's orthographic branch: extra1.x is texels per
        // world unit, extra1.z is the orthographic flag. The model slot is unused by the
        // shadow AS/MS and passed as identity for clarity.
        float identity[16];
        Common::Math::Identity4x4(identity);
        const float extra0[4] = { 0.0f, 0.0f, 0.0f, in.lodThresholdPx };
        const float extra1[4] = { in.texelsPerWorldUnit, 0.0f, 1.0f, 0.0f };
        const float extra2[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        const RhiGpuAddress cameraCbGpu = in.frameConstants->PushCameraCB(
            in.lightViewProjection, identity, extra0, extra1, extra2);

        const uint32_t instanceCount = in.instances->GetInstanceCount();

        ClusterSelectParams selectParams{};
        selectParams.viewProjection = in.lightViewProjection;
        selectParams.cameraPos[0] = 0.0f;
        selectParams.cameraPos[1] = 0.0f;
        selectParams.cameraPos[2] = 0.0f;
        selectParams.lodThresholdPx = in.lodThresholdPx;
        selectParams.projScale = in.texelsPerWorldUnit;
        selectParams.zNear = 0.0f;
        selectParams.orthographic = true;
        selectParams.instanceCount = instanceCount;
        selectParams.groupCount = in.clusterBuffer->GetTotalGroupCount();
        selectParams.pageOffsetTableVA = in.pageOffsetTableVA;
        selectParams.pagePoolVA = in.pagePoolVA;
        selectParams.collectStats = in.collectStats;
        const std::string detailSuffix = "_c" + std::to_string(in.cascadeIndex);
        GpuTimestampProfiler* detail = (in.detailProfiler && in.detailProfiler->IsDetailEnabled())
            ? in.detailProfiler : nullptr;
        selectParams.detailProfiler = detail;
        selectParams.detailTag = "Shadow";
        selectParams.detailSuffix = detailSuffix.c_str();

        // VG-a for the cascade: pass 1 tests against this cascade's HZB of the previous frame, with
        // the light VP it was built with (the cascade box moves with the camera, so the VP differs
        // frame to frame; the test reprojects the world-space sphere through the old VP).
        const bool occlusion = !in.selectOnly && in.hzb && in.hzb->IsInitialized() && in.shadowMapResource &&
                               in.shadowArraySrv.ptr != 0 && in.shadowMapSize > 0 && in.srvHeap;
        if (occlusion && in.hzb->IsValidFor(in.shadowMapSize, in.shadowMapSize)) {
            selectParams.occlusion.enabled = true;
            selectParams.occlusion.hzbViewProjection = in.hzb->ViewProjection();
            selectParams.occlusion.hzbVA = in.hzb->GetPyramidVA();
            selectParams.occlusion.hzbWidth = in.hzb->Width();
            selectParams.occlusion.hzbHeight = in.hzb->Height();
            selectParams.occlusion.hzbLevels = in.hzb->LevelCount();
        }

        in.culling->RecordSelect(*in.cmdList, in.frameIndex, in.viewSlot, selectParams,
                                  in.clusterBuffer->GetClusterDescGpuVA(),
                                  in.clusterBuffer->GetGroupDescGpuVA(),
                                  in.clusterBuffer->GetNodeDescGpuVA(),
                                  in.instances->GetGpuVA(in.frameIndex));

        if (in.srvHeap) {
            DescriptorHeap* heaps[] = { in.srvHeap };
            in.cmdList->SetDescriptorHeaps(1, heaps);
        }
        auto drawList = [&](D3D12_GPU_VIRTUAL_ADDRESS visibleVA, D3D12_GPU_VIRTUAL_ADDRESS counterVA, ID3D12Resource* args) {
            in.cmdList->SetGraphicsRootSignature(rootSig);
            in.cmdList->SetPipelineState(pso);
            if (cameraCbGpu != 0) {
                in.cmdList->SetGraphicsRootConstantBufferView(0, cameraCbGpu);
            }
            in.cmdList->SetGraphicsRootShaderResourceView(1, in.pagePoolVA);
            in.cmdList->SetGraphicsRootShaderResourceView(2, in.instances->GetGpuVA(in.frameIndex));
            in.cmdList->SetGraphicsRootShaderResourceView(3, visibleVA);
            in.cmdList->SetGraphicsRootShaderResourceView(4, counterVA);
            if (!in.selectOnly) {
                cmdList6->ExecuteIndirect(in.culling->GetDispatchMeshCommandSignature(), 1, args, 0, nullptr, 0);
            }
        };

        // Everything above still runs when selectOnly is set -- the select dispatch, the root
        // bindings and the barriers -- so the difference this makes to the Shadow timing is the
        // cost of the draw alone.
        if (detail) {
            detail->BeginDetailScope(in.cmdList->Get(), "Shadow.Draw" + detailSuffix);
        }
        drawList(in.culling->GetVisibleListVA(in.frameIndex, in.viewSlot), in.culling->GetCounterVA(in.frameIndex, in.viewSlot),
                 in.culling->GetArgsResource(in.frameIndex, in.viewSlot));
        if (detail) {
            detail->EndDetailScope(in.cmdList->Get());
        }

        if (occlusion) {
            // Same steps as DrawMainIndirect: HZB of this cascade's depth so far (cleared + pass 1),
            // retest, draw the survivors. The whole cascade array goes to NON_PIXEL_SHADER_RESOURCE
            // for the build and back to DEPTH_WRITE; the cascade DSV stays bound, nothing draws meanwhile.
            if (detail) {
                detail->BeginDetailScope(in.cmdList->Get(), "Shadow.Hzb" + detailSuffix);
            }
            const D3D12_RESOURCE_BARRIER toSrv = CD3DX12_RESOURCE_BARRIER::Transition(
                in.shadowMapResource, D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            in.cmdList->Get()->ResourceBarrier(1, &toSrv);
            in.hzb->RecordArraySlice(*in.cmdList, in.shadowArraySrv, in.shadowSlice, in.shadowOriginX, in.shadowOriginY,
                                     in.shadowMapSize, in.shadowMapSize, in.hzbReduceShift, in.lightViewProjection);
            const D3D12_RESOURCE_BARRIER toDepth = CD3DX12_RESOURCE_BARRIER::Transition(
                in.shadowMapResource, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            in.cmdList->Get()->ResourceBarrier(1, &toDepth);
            if (detail) {
                detail->EndDetailScope(in.cmdList->Get());
                detail->BeginDetailScope(in.cmdList->Get(), "Shadow.Retest" + detailSuffix);
            }

            ClusterSelectParams retestParams = selectParams;
            retestParams.occlusion.enabled = true;
            retestParams.occlusion.hzbViewProjection = in.hzb->ViewProjection();
            retestParams.occlusion.hzbVA = in.hzb->GetPyramidVA();
            retestParams.occlusion.hzbWidth = in.hzb->Width();
            retestParams.occlusion.hzbHeight = in.hzb->Height();
            retestParams.occlusion.hzbLevels = in.hzb->LevelCount();
            if (in.culling->RecordOcclusionRetest(*in.cmdList, in.frameIndex, in.viewSlot, retestParams,
                                                  in.instances->GetGpuVA(in.frameIndex))) {
                drawList(in.culling->GetRetestVisibleListVA(in.frameIndex, in.viewSlot),
                         in.culling->GetRetestCounterVA(in.frameIndex, in.viewSlot),
                         in.culling->GetRetestArgsResource(in.frameIndex, in.viewSlot));
            }
            if (detail) {
                detail->EndDetailScope(in.cmdList->Get());
            }
        }

        in.culling->RecordRelease(*in.cmdList, in.frameIndex, in.viewSlot);

        // The GPU-side visible-cluster count is not read back, so only the instance count
        // (the CPU-visible quantity) is reported; clustersDispatched stays 0 for this path.
        stats.itemsConsidered = instanceCount;
        stats.itemsDrawn = instanceCount;

        return stats;
    }

    // CONTRACT: when the returned stats.itemsConsidered == 0 this function has recorded NOTHING
    // on the command list (every early-out precedes the first cmdList call; PushCameraCB only
    // writes upload memory), and the caller falls back to the CPU-driven Draw.
    ClusterDrawStats ClusterDrawSubmitter::DrawMainIndirect(const ClusterMainIndirectInputs& in)
    {
        ClusterDrawStats stats{};

        if (!in.encoder || !in.cmdList || !in.pipelineStateCache || !in.srvHeap || !in.frameConstants ||
            !in.camera || !in.viewport || !in.scissorRect || !in.culling || !in.instances ||
            !in.materials || !in.clusterBuffer) {
            return stats;
        }
        if (!in.culling->IsValid() || !in.instances->IsValid() || in.instances->GetInstanceCount() == 0 ||
            !in.clusterBuffer->IsValid() || !in.materials->IsValid()) {
            return stats;
        }
        // The PS indexes the material table with the instance index; a short table would read garbage.
        if (in.materials->GetMaterialCount() < in.instances->GetInstanceCount()) {
            return stats;
        }
        if (in.pageOffsetTableVA == 0 || in.pagePoolVA == 0) {
            return stats;
        }

        RootSignature& rootSig = in.pipelineStateCache->GetClusterIndirectGBufferRootSignature();
        PipelineState& pso = in.pipelineStateCache->GetClusterIndirectGBufferPipelineState();
        if (!rootSig.Get() || !pso.Get()) {
            return stats;
        }

        ComPtr<ID3D12GraphicsCommandList6> cmdList6;
        const HRESULT hr = in.cmdList->Get()->QueryInterface(IID_PPV_ARGS(&cmdList6));
        if (FAILED(hr) || !cmdList6) {
            static bool loggedOnce = false;
            if (!loggedOnce) {
                DebugLog("ClusterDrawSubmitter::DrawMainIndirect: ID3D12GraphicsCommandList6 not available.\n");
                loggedOnce = true;
            }
            return stats;
        }

        const MainViewCamera view = ComputeMainViewCamera(*in.camera, in.viewport);
        const float* camPos = view.camPos;
        const float extra0[4] = { camPos[0], camPos[1], camPos[2], in.lodThresholdPx };
        const float extra1[4] = { view.projScale, view.nearClip, 0.0f, static_cast<float>(in.debugMode) };
        // extra2.x carries g_nullTextureSrvIndex, a uint in HLSL: store the bit pattern, not a converted value.
        float extra2[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        std::memcpy(&extra2[0], &in.nullTextureSrvIndex, sizeof(uint32_t));
        float faceExtra[3][4];
        PackToonFaceExtras(in.toonFace, faceExtra);
        const RhiGpuAddress cameraCbGpu = in.frameConstants->PushCameraCB(
            in.camera->GetPV(), in.camera->GetProj(), extra0, extra1, extra2,
            faceExtra[0], faceExtra[1], faceExtra[2]);

        const uint32_t instanceCount = in.instances->GetInstanceCount();

        ClusterSelectParams selectParams{};
        selectParams.viewProjection = in.camera->GetPV();
        selectParams.cameraPos[0] = camPos[0];
        selectParams.cameraPos[1] = camPos[1];
        selectParams.cameraPos[2] = camPos[2];
        selectParams.lodThresholdPx = in.lodThresholdPx;
        selectParams.projScale = view.projScale;
        selectParams.zNear = view.nearClip;
        selectParams.orthographic = false;
        // Instances carry singleSided; back mode cone-culls them like material mode (doubleSided /
        // MASK instances keep every cluster, matching the cull-none rasterization they need).
        selectParams.coneCull = in.pipelineStateCache->GetGBufferCull() == RasterCullSelection::Back ||
                                in.pipelineStateCache->GetGBufferCull() == RasterCullSelection::Material;
        selectParams.instanceCount = instanceCount;
        selectParams.groupCount = in.clusterBuffer->GetTotalGroupCount();
        selectParams.pageOffsetTableVA = in.pageOffsetTableVA;
        selectParams.pagePoolVA = in.pagePoolVA;
        selectParams.collectStats = in.collectStats;

        // VG-a pass 1 tests against the HZB of the previous frame, with the VP it was built with.
        const uint32_t viewW = static_cast<uint32_t>(in.viewport->Width);
        const uint32_t viewH = static_cast<uint32_t>(in.viewport->Height);
        const bool occlusion = in.hzb && in.hzb->IsInitialized() && in.depthResource && in.depthSrv.ptr != 0 &&
                               viewW > 0 && viewH > 0;
        if (occlusion && in.hzb->IsValidFor(viewW, viewH)) {
            selectParams.occlusion.enabled = true;
            selectParams.occlusion.hzbViewProjection = in.hzb->ViewProjection();
            selectParams.occlusion.hzbVA = in.hzb->GetPyramidVA();
            selectParams.occlusion.hzbWidth = in.hzb->Width();
            selectParams.occlusion.hzbHeight = in.hzb->Height();
            selectParams.occlusion.hzbLevels = in.hzb->LevelCount();
        }

        in.culling->RecordSelect(*in.cmdList, in.frameIndex, in.viewSlot, selectParams,
                                  in.clusterBuffer->GetClusterDescGpuVA(),
                                  in.clusterBuffer->GetGroupDescGpuVA(),
                                  in.clusterBuffer->GetNodeDescGpuVA(),
                                  in.instances->GetGpuVA(in.frameIndex));

        DescriptorHeap* heaps[] = { in.srvHeap };
        in.cmdList->SetDescriptorHeaps(1, heaps);
        auto drawList = [&](D3D12_GPU_VIRTUAL_ADDRESS visibleVA, D3D12_GPU_VIRTUAL_ADDRESS counterVA, ID3D12Resource* args) {
            in.encoder->SetViewports(reinterpret_cast<const RhiViewport*>(in.viewport), 1);
            in.encoder->SetScissors(reinterpret_cast<const RhiRect*>(in.scissorRect), 1);
            in.cmdList->SetGraphicsRootSignature(rootSig);
            in.cmdList->SetPipelineState(pso);
            if (cameraCbGpu != 0) {
                in.cmdList->SetGraphicsRootConstantBufferView(0, cameraCbGpu);
            }
            in.cmdList->SetGraphicsRootShaderResourceView(1, in.pagePoolVA);
            in.cmdList->SetGraphicsRootShaderResourceView(2, in.instances->GetGpuVA(in.frameIndex));
            in.cmdList->SetGraphicsRootShaderResourceView(3, visibleVA);
            in.cmdList->SetGraphicsRootShaderResourceView(4, counterVA);
            in.cmdList->SetGraphicsRootShaderResourceView(5, in.materials->GetGpuVA(in.frameIndex));
            cmdList6->ExecuteIndirect(in.culling->GetDispatchMeshCommandSignature(), 1, args, 0, nullptr, 0);
        };
        drawList(in.culling->GetVisibleListVA(in.frameIndex, in.viewSlot), in.culling->GetCounterVA(in.frameIndex, in.viewSlot),
                 in.culling->GetArgsResource(in.frameIndex, in.viewSlot));

        if (occlusion) {
            // Build this frame's HZB from the depth so far (VS-path opaque items + pass 1), retest the
            // clusters pass 1 deferred against it and draw the survivors. The HZB is kept for the next
            // frame's pass 1. The depth stays bound as the DSV; nothing draws while it is an SRV.
            const D3D12_RESOURCE_BARRIER toSrv = CD3DX12_RESOURCE_BARRIER::Transition(
                in.depthResource, D3D12_RESOURCE_STATE_DEPTH_WRITE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
            in.cmdList->Get()->ResourceBarrier(1, &toSrv);
            in.hzb->Record(*in.cmdList, in.depthSrv, viewW, viewH, in.camera->GetPV());
            const D3D12_RESOURCE_BARRIER toDepth = CD3DX12_RESOURCE_BARRIER::Transition(
                in.depthResource, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_DEPTH_WRITE);
            in.cmdList->Get()->ResourceBarrier(1, &toDepth);

            ClusterSelectParams retestParams = selectParams;
            retestParams.occlusion.enabled = true;
            retestParams.occlusion.hzbViewProjection = in.hzb->ViewProjection();
            retestParams.occlusion.hzbVA = in.hzb->GetPyramidVA();
            retestParams.occlusion.hzbWidth = in.hzb->Width();
            retestParams.occlusion.hzbHeight = in.hzb->Height();
            retestParams.occlusion.hzbLevels = in.hzb->LevelCount();
            if (in.culling->RecordOcclusionRetest(*in.cmdList, in.frameIndex, in.viewSlot, retestParams,
                                                  in.instances->GetGpuVA(in.frameIndex))) {
                drawList(in.culling->GetRetestVisibleListVA(in.frameIndex, in.viewSlot),
                         in.culling->GetRetestCounterVA(in.frameIndex, in.viewSlot),
                         in.culling->GetRetestArgsResource(in.frameIndex, in.viewSlot));
            }
        }

        in.culling->RecordRelease(*in.cmdList, in.frameIndex, in.viewSlot);

        // The GPU-side visible-cluster count is not read back, so only the instance count
        // (the CPU-visible quantity) is reported; clustersDispatched stays 0 for this path.
        stats.itemsConsidered = instanceCount;
        stats.itemsDrawn = instanceCount;

        return stats;
    }
}
