---
title: [レビュー] 依存違反: Renderer から出る依存 (6 件)
status: done
agent: claude
model: claude-opus-5-5
auto: true
priority: 2
created: 2026-12-02
updated: 2026-12-03
source: Work Hub レビュー地図 (2026-12-02T00:51:18+09:00)
review_nodes: cpp:SasamiEngine::Renderer::ParticleCharacter::SurfaceTriangle, cpp:SasamiEngine::Renderer::Runtime::RenderEngine, cpp:SasamiEngine::Renderer::Voxel::AsyncWindowProjection::Job, cpp:SasamiEngine::Renderer::Voxel::VoxelChunkStreamer::Job, cpp:SasamiEngine::Renderer::CheckState, cpp:SasamiEngine::Renderer::VirtualShadow::Checker, cpp:SasamiEngine::Renderer::ReflectionProbeSystem, cpp:SasamiEngine::Renderer::SurfaceCache::Point2, cpp:SasamiEngine::Renderer::ClusterVertexRaster, cpp:SasamiEngine::Renderer::Lightmap::Uv, cpp:SasamiEngine::Renderer::Anim::LocomotionRig, cpp:SasamiEngine::Renderer::Anim::TwoBoneIkResult, cpp:SasamiEngine::Renderer::Graph::RenderGraph::PassNode, cpp:SasamiEngine::Renderer::RenderPassRegistry::PhaseCompletionNodeEntry, cpp:SasamiEngine::Renderer::Voxel::AxisRange, cpp:SasamiEngine::Renderer::Voxel::ScreenPoint, cpp:SasamiEngine::Renderer::Clouds::RayResult, cpp:SasamiEngine::Renderer::Crowd::CrowdCullInputs, cpp:SasamiEngine::Renderer::ParticleCharacter::MolecularStepParamsGpu, cpp:SasamiEngine::Renderer::ParticleCharacter::SweptSphereCollider, cpp:SasamiEngine::Renderer::ClusterGpuCulling::ViewSlotResources, cpp:SasamiEngine::Renderer::Backends::DirectX12::Dx12GraphicsDevice::Dx12SBT, cpp:SasamiEngine::Renderer::Crowd::CullParamsGpu, cpp:SasamiEngine::Renderer::Culling::HzbLevelParamsGpu, cpp:SasamiEngine::Renderer::Fluid::IsoParamsGpu, cpp:SasamiEngine::Renderer::SurfaceCache::SurfaceCacheSunParamsGpu, cpp:SasamiEngine::Renderer::Frame::RendererFrameCoordinator::FrameContext, cpp:SasamiEngine::Renderer::RHI::RhiRenderPassDesc, cpp:SasamiEngine::Common::Math::Pcg32, cpp:SasamiEngine::Common::Graphics::GIBakeStatus, cpp:SasamiEngine::Common::Graphics::SsaoStabilitySettings, cpp:SasamiEngine::Common::Boot::InitTaskScheduler, cpp:SasamiEngine::Common::Boot::MainThreadTaskPump, cpp:SasamiEngine::Common::JobSystem::JobCounter, cpp:SasamiEngine::Renderer::Resources::RenderTargetPool, cpp:SasamiEngine::Renderer::IrradianceProbeGrid, cpp:SasamiEngine::Renderer::Scene::LightSystem, cpp:SasamiEngine::Renderer::Resources::RenderPipelineStateCache, cpp:SasamiEngine::Renderer::Scene::SceneSubmitter, cpp:SasamiEngine::Renderer::ReflectionProbeSet, cpp:SasamiEngine::Renderer::VirtualShadow::VirtualShadowPageTable, cpp:SasamiEngine::Renderer::Resources::SrvDescriptorAllocator, cpp:SasamiEngine::Renderer::Config::RenderFeatureSettings, cpp:SasamiEngine::Renderer::Scene::Skybox, cpp:SasamiEngine::Renderer::VirtualShadow::VirtualShadowClipmap, cpp:SasamiEngine::Renderer::GpuTimestampProfiler, cpp:SasamiEngine::Renderer::SWRTExecutor, cpp:SasamiEngine::Renderer::ReflectionProbeCapture, cpp:SasamiEngine::Renderer::Scene::MeshBuffer, cpp:SasamiEngine::Renderer::Particles::ParticleSystem, cpp:SasamiEngine::Renderer::SurfaceCache::MeshCard, cpp:SasamiEngine::Renderer::ClusterGpuCulling, cpp:SasamiEngine::Renderer::GpuSoftwareRayTracer, cpp:SasamiEngine::Renderer::RenderPassRegistry, cpp:SasamiEngine::Renderer::Graph::RenderGraph, cpp:SasamiEngine::Renderer::OceanSurfaceHeightField, cpp:SasamiEngine::Renderer::AutoExposure, cpp:SasamiEngine::Renderer::RenderPassBuilderCatalog, cpp:SasamiEngine::Renderer::BloomRenderer, cpp:SasamiEngine::Renderer::RayMarchRenderPass, cpp:SasamiEngine::Renderer::ContactShadowRenderPass, cpp:SasamiEngine::Renderer::FoamSpriteRenderPass, cpp:SasamiEngine::Renderer::Graph::ResourceHandle, cpp:SasamiEngine::Renderer::RenderPassRequirements, cpp:SasamiEngine::Renderer::AerialPerspectiveRenderPass, cpp:SasamiEngine::Renderer::CrowdRenderPass, cpp:SasamiEngine::Renderer::FluidBackdropCopyRenderPass, cpp:SasamiEngine::Renderer::FluidDebugParticlesRenderPass, cpp:SasamiEngine::Renderer::FoamThicknessRenderPass, cpp:SasamiEngine::Renderer::FxaaRenderPass, cpp:SasamiEngine::Renderer::LensFlareRenderPass, cpp:SasamiEngine::Renderer::LightShaftRenderPass, cpp:SasamiEngine::Renderer::MeshShaderRenderPass, cpp:SasamiEngine::Renderer::SmokeVolumeSim, cpp:SasamiEngine::Renderer::FluidHeightfieldSim, cpp:SasamiEngine::Renderer::WaterFogSheet, cpp:SasamiEngine::Renderer::Voxel::OccupancyBitGrid, cpp:SasamiEngine::Renderer::Voxel::WindParticleSystem, cpp:SasamiEngine::Renderer::Crowd::CrowdSystem, cpp:SasamiEngine::Renderer::Clouds::CloudNoiseTextures, cpp:SasamiEngine::Renderer::Voxel::ProjectedWindField, cpp:SasamiEngine::Renderer::Clouds::VoxelCloudFields, cpp:SasamiEngine::Renderer::Crowd::CrowdVatGpuAsset, cpp:SasamiEngine::Renderer::Voxel::WindGustParamsGpu, cpp:SasamiEngine::Renderer::ParticleCharacter::IParticleCollider, cpp:SasamiEngine::Common::Simulation::DynamicWindSources, cpp:SasamiEngine::Renderer::Fluid::GpuIsoSurfaceExtractor, cpp:SasamiEngine::Renderer::VoxelWindFieldBinding, cpp:SasamiEngine::Renderer::RHI::CommandList, cpp:SasamiEngine::Renderer::RHI::Resource, cpp:SasamiEngine::Renderer::RHI::IRhiDevice, cpp:SasamiEngine::Renderer::RHI::RhiAttachmentDesc, cpp:SasamiEngine::Renderer::Scene::MeshBuffer::GPUItem, cpp:SasamiEngine::Renderer::Scene::SkinnedMeshBuffer::GPUItem, cpp:SasamiEngine::Renderer::Backends::DirectX12::Dx12GraphicsDevice::Dx12AccelStruct, cpp:SasamiEngine::Renderer::Backends::Vulkan::VulkanGraphicsDevice::VulkanRhiResource, cpp:SasamiEngine::Renderer::RHI::RhiExtent3D, cpp:SasamiEngine::Renderer::BloomRenderer::Mip, cpp:SasamiEngine::Renderer::ClusterPagePool::OffsetTableSlot, cpp:SasamiEngine::Renderer::ClusterPagePool::UploadRing, cpp:SasamiEngine::Renderer::ClusterVertexRaster::Buffer, cpp:SasamiEngine::Renderer::RHI::CommandAllocator
review_findings: f.segv.seg.renderer|seg.common, f.segv.seg.renderer|seg.foundation, f.segv.seg.renderer|seg.render-core, f.segv.seg.renderer|seg.render-graph, f.segv.seg.renderer|seg.render-sim, f.segv.seg.renderer|seg.rhi
---

## 背景

同じセグメントから出る依存違反を束ねた。元側のコードを 1 回読んで、まとめて直す。

関係する指摘の 1 件ごとに、結果 (直した / 誤検知 / 見送り) と理由を本文に書く。

## 対象のクラス

- `SurfaceTriangle` (セグメント: Renderer / 役割: 表面サンプリング用三角形) — Source/Renderer/ParticleCharacter/SurfaceSampleSet.cpp:15
- `RenderEngine` (セグメント: Renderer / 役割: レンダラー本体の統括) — Source/Renderer/Runtime/Renderer.h:139
- `Job` (セグメント: Renderer / 役割: 非同期風射影ジョブ) — Source/Renderer/Voxel/AsyncWindowProjection.cpp:42
- `Job` (セグメント: Renderer / 役割: ボクセルチャンク生成ジョブ) — Source/Renderer/Voxel/VoxelChunkStreamer.cpp:26
- `CheckState` (セグメント: Renderer / 役割: 反射プローブ自己テストの検証状態) — Source/Renderer/GI/ReflectionProbeSelfTest.cpp:20
- `Checker` (セグメント: Renderer / 役割: 仮想シャドウ自己テスト検証器) — Source/Renderer/VirtualShadow/VirtualShadowSelfTest.cpp:21
- `ReflectionProbeSystem` (セグメント: Renderer) — Source/Renderer/GI/ReflectionProbeSystem.h:24
- `Point2` (セグメント: Renderer / 役割: メッシュカード用2D点) — Source/Renderer/SurfaceCache/MeshCards.cpp:11
- `ClusterVertexRaster` (セグメント: Renderer / 役割: VGのメッシュシェーダ不使用GBuffer描画) — Source/Renderer/VirtualGeometry/ClusterVertexRaster.h:46
- `Uv` (セグメント: Renderer / 役割: テクセルベイク内のUV補助型) — Source/Renderer/Lightmap/LightmapTexelBake.cpp:11
- `LocomotionRig` (セグメント: Renderer / 役割: 移動アニメ自己テスト用リグ) — Source/Renderer/Animation/AnimSelfTest.cpp:368
- `TwoBoneIkResult` (セグメント: Renderer / 役割: 2ボーンIK結果) — Source/Renderer/Animation/TwoBoneIk.h:21
- `PassNode` (セグメント: Renderer / 役割: グラフのパスノード) — Source/Renderer/RenderGraph/RenderGraph.h:239
- `PhaseCompletionNodeEntry` (セグメント: Renderer / 役割: フェーズ完了ノード登録項目) — Source/Renderer/Passes/Core/RenderPassRegistry.h:73
- `AxisRange` (セグメント: Renderer / 役割: ソリッドマスクの軸範囲) — Source/Renderer/Voxel/SimGridSolidMask.cpp:10
- `ScreenPoint` (セグメント: Renderer / 役割: 風パーティクル画像用の画面座標点) — Source/Renderer/Voxel/WindParticleImage.cpp:19
- `RayResult` (セグメント: Renderer / 役割: ボクセル雲レイ結果) — Source/Renderer/Clouds/VoxelCloudMarcher.cpp:81
- `CrowdCullInputs` (セグメント: Renderer / 役割: 群衆カリング入力) — Source/Renderer/Crowd/CrowdGpuCuller.h:23
- `MolecularStepParamsGpu` (セグメント: Renderer / 役割: ステップ用GPUパラメータ) — Source/Renderer/ParticleCharacter/GpuMolecularBodyStepper.h:15
- `SweptSphereCollider` (セグメント: Renderer / 役割: 移動球をカプセルとして扱う衝突体) — Source/Renderer/ParticleCharacter/ParticleColliders.h:16
- `ViewSlotResources` (セグメント: Renderer / 役割: ビューごとのGPUカリング資源束) — Source/Renderer/VirtualGeometry/ClusterGpuCulling.h:151
- `Dx12SBT` (セグメント: Renderer / 役割: DX12 シェーダバインディングテーブル) — Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.h:187
- `CullParamsGpu` (セグメント: Renderer / 役割: カリングパラメータGPU構造体) — Source/Renderer/Crowd/CrowdGpuCuller.cpp:24
- `HzbLevelParamsGpu` (セグメント: Renderer / 役割: HZBダウンサンプル用GPU構造体) — Source/Renderer/Culling/GpuHzbBuilder.cpp:24
- `IsoParamsGpu` (セグメント: Renderer / 役割: 等値面シェーダ定数のミラー) — Source/Renderer/Fluid/GpuIsoSurfaceExtractor.cpp:23
- `SurfaceCacheSunParamsGpu` (セグメント: Renderer / 役割: 太陽シャドウCS用パラメータ) — Source/Renderer/SurfaceCache/GpuSurfaceCacheSunLighter.cpp:27
- `FrameContext` (セグメント: Renderer / 役割: フレーム別GPU資源の束) — Source/Renderer/Frame/RendererFrameCoordinator.h:15
- `RhiRenderPassDesc` (セグメント: Renderer / 役割: レンダーパス記述) — Source/Renderer/RHI/RhiTypes.h:473
- `Pcg32` (セグメント: Common) — Source/Common/Math/Pcg32.h:9
- `GIBakeStatus` (セグメント: Common / 役割: GI ベイク状況) — Source/Common/Graphics/GIBakeStatus.h:19
- `SsaoStabilitySettings` (セグメント: Common / 役割: SSAO安定化設定) — Source/Common/Graphics/SsaoStabilitySettings.h:27
- `InitTaskScheduler` (セグメント: 基盤ユーティリティ / 役割: 初期化タスクの依存順ディスパッチャ) — Source/Common/Boot/InitTaskScheduler.h:24
- `MainThreadTaskPump` (セグメント: 基盤ユーティリティ / 役割: メインスレッド初期化処理の時間分割実行器) — Source/Common/Boot/MainThreadTaskPump.h:22
- `JobCounter` (セグメント: 基盤ユーティリティ / 役割: フォーク・ジョイン同期カウンタ) — Source/Common/Jobs/JobCounter.h:14
- `RenderTargetPool` (セグメント: レンダラー中核リソース・シーン / 役割: レンダーターゲットと深度の管理) — Source/Renderer/Resources/RenderTargetPool.h:11
- `IrradianceProbeGrid` (セグメント: レンダラー中核リソース・シーン / 役割: 放射照度プローブGI) — Source/Renderer/GI/IrradianceProbeGrid.h:37
- `LightSystem` (セグメント: レンダラー中核リソース・シーン / 役割: ライト管理とシャドウパス実行) — Source/Renderer/Scene/LightSystem.h:23
- `RenderPipelineStateCache` (セグメント: レンダラー中核リソース・シーン / 役割: 描画PSOとルートシグネチャのキャッシュ) — Source/Renderer/Resources/RenderPipelineStateCache.h:105
- `SceneSubmitter` (セグメント: レンダラー中核リソース・シーン / 役割: 描画項目とGPUテクスチャの所有者) — Source/Renderer/Scene/SceneSubmitter.h:40
- `ReflectionProbeSet` (セグメント: レンダラー中核リソース・シーン / 役割: プローブ一覧と撮影キューのCPU側) — Source/Renderer/GI/ReflectionProbeSet.h:36
- `VirtualShadowPageTable` (セグメント: レンダラー中核リソース・シーン / 役割: ページ管理のCPU参照実装) — Source/Renderer/VirtualShadow/VirtualShadowPageTable.h:13
- `SrvDescriptorAllocator` (セグメント: レンダラー中核リソース・シーン / 役割: SRVディスクリプタ割り当て) — Source/Renderer/Resources/SrvDescriptorAllocator.h:7
- `RenderFeatureSettings` (セグメント: レンダラー中核リソース・シーン / 役割: 機能設定のセッター群) — Source/Renderer/Config/RenderFeatureSettings.h:14
- `Skybox` (セグメント: レンダラー中核リソース・シーン / 役割: スカイボックス描画と環境資産管理) — Source/Renderer/Scene/Skybox.h:18
- `VirtualShadowClipmap` (セグメント: レンダラー中核リソース・シーン / 役割: 仮想シャドウのクリップマップ) — Source/Renderer/VirtualShadow/VirtualShadowClipmap.h:35
- `GpuTimestampProfiler` (セグメント: レンダラー中核リソース・シーン / 役割: GPUタイムスタンプ計測) — Source/Renderer/Profiling/GpuTimestampProfiler.h:22
- `SWRTExecutor` (セグメント: レンダラー中核リソース・シーン / 役割: SW/HWレイトレーシングパス実行) — Source/Renderer/RayTracing/SWRTExecutor.h:23
- `ReflectionProbeCapture` (セグメント: レンダラー中核リソース・シーン / 役割: 反射プローブのキューブ撮影とGPU資源) — Source/Renderer/GI/ReflectionProbeCapture.h:26
- `MeshBuffer` (セグメント: レンダラー中核リソース・シーン / 役割: メッシュのGPUバッファ所有) — Source/Renderer/Scene/MeshBuffer.h:14
- `ParticleSystem` (セグメント: レンダラー中核リソース・シーン / 役割: GPUパーティクルシステム) — Source/Renderer/Particles/ParticleSystem.h:33
- `MeshCard` (セグメント: レンダラー中核リソース・シーン / 役割: サーフェスキャッシュ用メッシュカード) — Source/Renderer/SurfaceCache/MeshCards.h:59
- `ClusterGpuCulling` (セグメント: レンダラー中核リソース・シーン / 役割: GPUクラスタ選択カリング) — Source/Renderer/VirtualGeometry/ClusterGpuCulling.h:66
- `GpuSoftwareRayTracer` (セグメント: レンダラー中核リソース・シーン / 役割: GPUソフトウェアレイトレーサ) — Source/Renderer/RayTracing/GpuSoftwareRayTracer.h:24
- `RenderPassRegistry` (セグメント: RenderGraph とレンダーパス / 役割: パス/ノード列の登録とグラフ構築) — Source/Renderer/Passes/Core/RenderPassRegistry.h:17
- `RenderGraph` (セグメント: RenderGraph とレンダーパス / 役割: パスの依存・バリア・実行を統括) — Source/Renderer/RenderGraph/RenderGraph.h:167
- `OceanSurfaceHeightField` (セグメント: RenderGraph とレンダーパス / 役割: CPU 海面の高さ場バッファ) — Source/Renderer/Passes/Fluid/OceanSurfaceHeightField.h:16
- `AutoExposure` (セグメント: RenderGraph とレンダーパス / 役割: GPU 測光による自動露出) — Source/Renderer/Passes/PostProcess/AutoExposure.h:27
- `RenderPassBuilderCatalog` (セグメント: RenderGraph とレンダーパス / 役割: パスビルダーの登録・検索カタログ) — Source/Renderer/Passes/Core/RenderPassBuilder.h:57
- `BloomRenderer` (セグメント: RenderGraph とレンダーパス / 役割: ミップチェーン式ブルーム) — Source/Renderer/Passes/PostProcess/BloomRenderer.h:25
- `RayMarchRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: 全画面 SDF レイマーチパス) — Source/Renderer/Passes/RayMarch/RayMarchRenderPass.h:16
- `ContactShadowRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: コンタクトシャドウの 1 段パス) — Source/Renderer/Passes/Lighting/ContactShadowRenderPass.h:16
- `FoamSpriteRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: 泡・飛沫のソフトスプライト描画) — Source/Renderer/Passes/Fluid/FoamSpriteRenderPass.h:35
- `ResourceHandle` (セグメント: RenderGraph とレンダーパス / 役割: リソース参照用ハンドル) — Source/Renderer/RenderGraph/RenderGraph.h:27
- `RenderPassRequirements` (セグメント: RenderGraph とレンダーパス / 役割: パス要件のデータ) — Source/Renderer/Passes/Core/RenderPassSetupContext.h:207
- `AerialPerspectiveRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: 空気遠近(大気散乱)の合成パス) — Source/Renderer/Passes/Sky/AerialPerspectiveRenderPass.h:18
- `CrowdRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: 群衆エージェントの GBuffer 描画) — Source/Renderer/Passes/Geometry/CrowdRenderPass.h:25
- `FluidBackdropCopyRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: 透過用に SceneColor を複製するパス) — Source/Renderer/Passes/Fluid/FluidBackdropCopyRenderPass.h:21
- `FluidDebugParticlesRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: 高さ場水のセル球デバッグ表示) — Source/Renderer/Passes/Fluid/FluidDebugParticlesRenderPass.h:20
- `FoamThicknessRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: 泡の厚みを描く最初のパス) — Source/Renderer/Passes/Fluid/FoamThicknessRenderPass.h:19
- `FxaaRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: トーンマップ後の FXAA パス) — Source/Renderer/Passes/PostProcess/FxaaRenderPass.h:22
- `LensFlareRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: レンズフレアのポストパス) — Source/Renderer/Passes/PostProcess/LensFlareRenderPass.h:41
- `LightShaftRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: ライトシャフト(ゴッドレイ)パス) — Source/Renderer/Passes/PostProcess/LightShaftRenderPass.h:21
- `MeshShaderRenderPass` (セグメント: RenderGraph とレンダーパス / 役割: クラスタ経路の不透明描画パス) — Source/Renderer/Passes/Geometry/MeshShaderRenderPass.h:15
- `SmokeVolumeSim` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 煙ボリュームGPUシミュ) — Source/Renderer/Fluid/SmokeVolumeSim.h:42
- `FluidHeightfieldSim` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 水面ハイトフィールドGPUシミュ) — Source/Renderer/Fluid/FluidHeightfieldSim.h:41
- `WaterFogSheet` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 水面霧シートのGPUシミュレーション実行) — Source/Renderer/Fluid/WaterFogSheet.h:38
- `OccupancyBitGrid` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 1bit占有ボクセル格子) — Source/Renderer/Voxel/OccupancyBitGrid.h:13
- `WindParticleSystem` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 風に流される追跡粒子系) — Source/Renderer/Voxel/WindParticleSystem.h:15
- `CrowdSystem` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 群衆の状態とGPU資源の統括) — Source/Renderer/Crowd/CrowdSystem.h:38
- `CloudNoiseTextures` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 雲ノイズのGPUテクスチャとSRV表) — Source/Renderer/Clouds/CloudNoiseTextures.h:23
- `ProjectedWindField` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 固体を回り込む定常風場) — Source/Renderer/Voxel/ProjectedWindField.h:58
- `VoxelCloudFields` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: ボクセル雲のフィールド束) — Source/Renderer/Clouds/VoxelCloudField.h:42
- `CrowdVatGpuAsset` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: VATアセットのGPUコピー) — Source/Renderer/Crowd/CrowdVatGpuAsset.h:50
- `WindGustParamsGpu` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: ガストのGPU定数構造体) — Source/Renderer/Voxel/WindGustParamsGpu.h:12
- `IParticleCollider` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 粒子コライダ抽象) — Source/Renderer/ParticleCharacter/MolecularBody.h:39
- `DynamicWindSources` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 動的風源リスト) — Source/Common/Simulation/DynamicWindSources.h:34
- `GpuIsoSurfaceExtractor` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: GPUマーチングテトラ等値面抽出) — Source/Renderer/Fluid/GpuIsoSurfaceExtractor.h:40
- `VoxelWindFieldBinding` (セグメント: GPU/CPU シミュレーション・ボクセル / 役割: 射影風のGPU公開バインディング) — Source/Renderer/Fluid/VoxelWindFieldBinding.h:15
- `CommandList` (セグメント: RHI・バックエンド / 役割: D3D12 コマンドリストのラッパ) — Source/Renderer/RHI/GraphicsDevice.h:181
- `Resource` (セグメント: RHI・バックエンド / 役割: D3D12 リソースのラッパ) — Source/Renderer/RHI/GraphicsDevice.h:115
- `IRhiDevice` (セグメント: RHI・バックエンド / 役割: API 非依存 RHI デバイス IF) — Source/Renderer/RHI/RhiDevice.h:75
- `RhiAttachmentDesc` (セグメント: RHI・バックエンド / 役割: レンダーパスのアタッチメント記述) — Source/Renderer/RHI/RhiTypes.h:461
- `GPUItem` (セグメント: Renderer / 役割: 静的メッシュのGPU項目) — Source/Renderer/Scene/MeshBuffer.h:17
- `GPUItem` (セグメント: Renderer / 役割: スキンメッシュのGPU項目) — Source/Renderer/Scene/SkinnedMeshBuffer.h:16
- `Dx12AccelStruct` (セグメント: Renderer / 役割: DX12 加速構造体) — Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.h:178
- `VulkanRhiResource` (セグメント: Renderer / 役割: Vulkan のバッファ/画像リソースレコード) — Source/Renderer/Backends/Vulkan/VulkanGraphicsDevice.h:247
- `RhiExtent3D` (セグメント: RHI・バックエンド / 役割: 3次元サイズの値型) — Source/Renderer/RHI/RhiTypes.h:356
- `Mip` (セグメント: Renderer / 役割: ブルームのミップ1段分) — Source/Renderer/Passes/PostProcess/BloomRenderer.h:56
- `OffsetTableSlot` (セグメント: Renderer / 役割: オフセット表のバッファスロット) — Source/Renderer/VirtualGeometry/ClusterPagePool.h:134
- `UploadRing` (セグメント: Renderer / 役割: アップロード用リングバッファ) — Source/Renderer/VirtualGeometry/ClusterPagePool.h:126
- `Buffer` (セグメント: Renderer / 役割: GPUバッファと状態の組) — Source/Renderer/VirtualGeometry/ClusterVertexRaster.h:85
- `CommandAllocator` (セグメント: RHI・バックエンド / 役割: D3D12 コマンドアロケータのラッパ) — Source/Renderer/RHI/GraphicsDevice.h:147

## 対象の関係

- `SurfaceTriangle` → `Pcg32` [呼び出し] — Source/Renderer/ParticleCharacter/SurfaceSampleSet.cpp:106
  - Source/Renderer/ParticleCharacter/SurfaceSampleSet.cpp:106 `const float r0 = rng.NextFloat();`
  - Source/Renderer/ParticleCharacter/SurfaceSampleSet.cpp:107 `const float r1 = rng.NextFloat();`
  - Source/Renderer/ParticleCharacter/SurfaceSampleSet.cpp:108 `const float r2 = rng.NextFloat();`
- `RenderEngine` → `GIBakeStatus` [所有/コンポーネント] — Source/Renderer/Runtime/Renderer.h:1518
  - Source/Renderer/Runtime/Renderer.h:1518 `GIBakeStatus m_giBakeStatus`
- `RenderEngine` → `SsaoStabilitySettings` [所有/コンポーネント] — Source/Renderer/Runtime/Renderer.h:1398
  - Source/Renderer/Runtime/Renderer.h:1398 `SsaoStabilitySettings m_ssaoStability`
- `RenderEngine` → `InitTaskScheduler` [呼び出し] 理由: 各機能の初期化を起動スケジューラに登録するため — Source/Renderer/Runtime/RendererInitialization.cpp:659
  - Source/Renderer/Runtime/RendererInitialization.cpp:659 `scheduler.AddMainThreadTask("SWRT.RayTracer", [this]() -> bool {`
  - Source/Renderer/Runtime/RendererInitialization.cpp:669 `const auto giTask = scheduler.AddMainThreadTask("GI.ProbeGrid", [this]() -> bool {`
  - Source/Renderer/Runtime/RendererInitialization.cpp:680 `scheduler.AddMainThreadTask("Debug.ProbeGridPass", [this]() -> bool {`
- `RenderEngine` → `MainThreadTaskPump` [呼び出し] — Source/Renderer/Runtime/RendererInitialization.cpp:827
  - Source/Renderer/Runtime/RendererInitialization.cpp:827 `pump.Execute(1e9);`
- `Job` → `JobCounter` [所有/コンポーネント] 理由: ジョブ完了を追跡するため — Source/Renderer/Voxel/AsyncWindowProjection.cpp:51
  - Source/Renderer/Voxel/AsyncWindowProjection.cpp:51 `Common::JobSystem::JobCounter counter`
- `Job` → `JobCounter` [所有/コンポーネント] 理由: ジョブ完了を追跡するため — Source/Renderer/Voxel/VoxelChunkStreamer.cpp:44
  - Source/Renderer/Voxel/VoxelChunkStreamer.cpp:44 `Common::JobSystem::JobCounter counter`
- `RenderEngine` → `RenderTargetPool` [呼び出し] 理由: 各パス入力に必要なテクスチャを参照するため — Source/Renderer/Runtime/Renderer.cpp:151
  - Source/Renderer/Runtime/Renderer.cpp:151 `m_renderTargetPool.GetSWRTShadowTexture().IsValid();`
  - Source/Renderer/Runtime/Renderer.cpp:162 `m_renderTargetPool.GetSWRTReflectionTexture().IsValid();`
  - Source/Renderer/Runtime/Renderer.cpp:167 `m_renderTargetPool.GetSSRSceneColorCopyTexture().IsValid() &&`
- `RenderEngine` → `IrradianceProbeGrid` [呼び出し] 理由: ライティング入力にプローブGPUアドレスを渡すため — Source/Renderer/Runtime/Renderer.cpp:259
  - Source/Renderer/Runtime/Renderer.cpp:259 `if (m_probeGrid.IsInitialized()) {`
  - Source/Renderer/Runtime/Renderer.cpp:260 `inputs.lighting.giProbeGridCbGpu = m_probeGrid.GetProbeGridCbGpuAddress();`
  - Source/Renderer/Runtime/Renderer.cpp:261 `inputs.lighting.giProbeDataGpu = m_probeGrid.GetProbeDataGpuVA();`
- `RenderEngine` → `LightSystem` [呼び出し] 理由: 設定値をライトシステムへ伝えるため — Source/Renderer/Runtime/Renderer.cpp:156
  - Source/Renderer/Runtime/Renderer.cpp:156 `m_lightSystem.SetDirectionalShadowSourceState(`
  - Source/Renderer/Runtime/Renderer.cpp:197 `m_lightSystem.SetAoMinOcclusion(m_settings.aoMinOcclusion);`
  - Source/Renderer/Runtime/Renderer.cpp:198 `m_lightSystem.SetSkyAmbient(m_settings.skyAmbientIntensity, m_settings.skyAmbientSkyColor,`
- `RenderEngine` → `RenderPipelineStateCache` [呼び出し] 理由: パイプライン状態の有無や設定を取得するため — Source/Renderer/Runtime/Renderer.cpp:145
  - Source/Renderer/Runtime/Renderer.cpp:145 `: m_pipelineStateCache.GetMeshShaderPipelineState().Get() != nullptr &&`
  - Source/Renderer/Runtime/Renderer.cpp:146 `m_pipelineStateCache.GetMeshShaderRootSignature().Get() != nullptr);`
  - Source/Renderer/Runtime/Renderer.h:1091 `RasterCullSelection GetGBufferCull() const { return m_pipelineStateCache.GetGBufferCull(); }`
- `RenderEngine` → `SceneSubmitter` [呼び出し] 理由: スキンプロキシ等のシーン提出を委譲するため — Source/Renderer/Runtime/Renderer.cpp:838
  - Source/Renderer/Runtime/Renderer.cpp:838 `m_sceneSubmitter.SubmitSkinnedRenderProxies(std::move(proxies));`
  - Source/Renderer/Runtime/Renderer.cpp:844 `m_sceneSubmitter.SubmitSkinnedRenderProxies(std::move(proxies), &m_frameCoordinator, frame);`
  - Source/Renderer/Runtime/Renderer.cpp:853 `m_sceneSubmitter.ClearSkinnedRenderProxies();`
- `CheckState` → `ReflectionProbeSet` [呼び出し] 理由: 自己テストが set.Add でプローブを登録するため — Source/Renderer/GI/ReflectionProbeSelfTest.cpp:266
  - Source/Renderer/GI/ReflectionProbeSelfTest.cpp:266 `const int bigBox = set.Add(MakeBox(0.0f, 8.0f));`
  - Source/Renderer/GI/ReflectionProbeSelfTest.cpp:267 `const int smallBox = set.Add(MakeBox(1.0f, 2.0f));`
  - Source/Renderer/GI/ReflectionProbeSelfTest.cpp:268 `const int mid = set.Add(MakeBox(-1.0f, 4.0f));`
- `Checker` → `VirtualShadowPageTable` [呼び出し] 理由: 自己テストで操作と結果確認をするため — Source/Renderer/VirtualShadow/VirtualShadowSelfTest.cpp:135
  - Source/Renderer/VirtualShadow/VirtualShadowSelfTest.cpp:135 `smallTable.Reset(2, 4);`
  - Source/Renderer/VirtualShadow/VirtualShadowSelfTest.cpp:136 `smallTable.Request(1, 5, 5);`
  - Source/Renderer/VirtualShadow/VirtualShadowSelfTest.cpp:137 `smallTable.Request(0, 3, 2);`
- `RenderEngine` → `SrvDescriptorAllocator` [呼び出し] 理由: 記述子割当とヒープバインドに使うため — Source/Renderer/Runtime/Renderer.cpp:215
  - Source/Renderer/Runtime/Renderer.cpp:215 `inputs.execution.srvHeap = m_srvAllocator.GetHeap();`
  - Source/Renderer/Runtime/RendererGraphicsCommands.cpp:106 `if (!m_srvAllocator.Allocate(1, cpu, gpu)) {`
  - Source/Renderer/Runtime/RendererGraphicsCommands.cpp:240 `DescriptorHeap* heaps[] = { m_srvAllocator.GetHeap() };`
- `RenderEngine` → `RenderFeatureSettings` [呼び出し] 理由: 設定オブジェクトへセッターを転送するため — Source/Renderer/Runtime/Renderer.h:365
  - Source/Renderer/Runtime/Renderer.h:365 `void SetIblIntensity(float intensity) { m_settings.SetIblIntensity(intensity); }`
  - Source/Renderer/Runtime/Renderer.h:477 `void SetRayTracingMaxBounceCount(uint32_t count) { m_settings.SetRayTracingMaxBounceCount(count); }`
  - Source/Renderer/Runtime/Renderer.h:485 `m_settings.SetRasterSoftwareRayTracedDirectionalShadowEnabled(enabled);`
- `RenderEngine` → `Skybox` [呼び出し] 理由: ライティング入力にIBL SRVを渡すため — Source/Renderer/Runtime/Renderer.cpp:256
  - Source/Renderer/Runtime/Renderer.cpp:256 `inputs.lighting.iblSrvTable = m_skybox.GetIblSrvTable();`
  - Source/Renderer/Runtime/Renderer.cpp:257 `inputs.lighting.iblSpecularSrvTable = m_skybox.GetIblSpecularSrvTable();`
  - Source/Renderer/Runtime/Renderer.cpp:572 `m_skybox.Shutdown();`
- `Checker` → `VirtualShadowClipmap` [呼び出し] 理由: 自己テストで構築とレベル選択を確認するため — Source/Renderer/VirtualShadow/VirtualShadowSelfTest.cpp:53
  - Source/Renderer/VirtualShadow/VirtualShadowSelfTest.cpp:53 `clipmap.Build(settings, lightForward, view.cameraPos, view.pixelAngle);`
  - Source/Renderer/VirtualShadow/VirtualShadowSelfTest.cpp:54 `const std::vector<ClipmapLevel>& levels = clipmap.Levels();`
  - Source/Renderer/VirtualShadow/VirtualShadowSelfTest.cpp:63 `const int index = clipmap.SelectLevel(d);`
- `RenderEngine` → `GpuTimestampProfiler` [呼び出し] 理由: 計測結果と設定を転送するため — Source/Renderer/Runtime/Renderer.h:285
  - Source/Renderer/Runtime/Renderer.h:285 `return m_gpuTimestampProfiler.GetResults();`
  - Source/Renderer/Runtime/Renderer.h:289 `bool IsGpuTimingReady() const { return m_gpuTimestampProfiler.IsReady(); }`
  - Source/Renderer/Runtime/Renderer.h:292 `void SetGpuDetailTiming(bool enabled) { m_gpuTimestampProfiler.SetDetailEnabled(enabled); }`
- `RenderEngine` → `SWRTExecutor` [呼び出し] 理由: RT方針と結果の有効性を確認するため — Source/Renderer/Runtime/Renderer.cpp:135
  - Source/Renderer/Runtime/Renderer.cpp:135 `m_swrtExecutor.ResolveBehavior(m_settings.rayTracingPerformancePreset);`
  - Source/Renderer/Runtime/Renderer.cpp:158 `policy.useSoftwareRayTracedDirectionalShadow && m_swrtExecutor.IsShadowCacheValid());`
  - Source/Renderer/Runtime/Renderer.cpp:177 `policy.useSoftwareRayTracedReflections && m_swrtExecutor.IsReflectionTextureWritten();`
- `ReflectionProbeSystem` → `ReflectionProbeCapture` [呼び出し] — Source/Renderer/GI/ReflectionProbeSystem.cpp:17
  - Source/Renderer/GI/ReflectionProbeSystem.cpp:17 `return m_capture.Initialize(device, std::move(srvAlloc), srvHeap) && m_constants.Initialize(device);`
  - Source/Renderer/GI/ReflectionProbeSystem.cpp:45 `if (!m_capture.Begin(slot, faceSize)) {`
  - Source/Renderer/GI/ReflectionProbeSystem.cpp:69 `const bool wanted = m_capture.IsCapturing() || (m_probes.PendingCount() > 0 && CanCapture(canCapture));`
- `RenderEngine` → `MeshBuffer` [呼び出し] 理由: 静的メッシュの頂点書込を委譲するため — Source/Renderer/Runtime/Renderer.cpp:867
  - Source/Renderer/Runtime/Renderer.cpp:867 `const auto& items = m_meshBuffer.Items();`
  - Source/Renderer/Runtime/Renderer.cpp:875 `if (!m_meshBuffer.IsVertexBufferCpuWritable(meshIndex)) {`
  - Source/Renderer/Runtime/Renderer.cpp:894 `return m_meshBuffer.WriteDynamicVertices(meshIndex, vertices, vertexCount, firstVertex, count,`
- `ReflectionProbeSystem` → `ReflectionProbeSet` [呼び出し] — Source/Renderer/GI/ReflectionProbeSystem.cpp:25
  - Source/Renderer/GI/ReflectionProbeSystem.cpp:25 `if (faceSize != m_probes.FaceSize()) {`
  - Source/Renderer/GI/ReflectionProbeSystem.cpp:26 `m_probes.SetFaceSize(faceSize);`
  - Source/Renderer/GI/ReflectionProbeSystem.cpp:27 `m_probes.InvalidateAll();`
- `RenderEngine` → `ParticleSystem` [呼び出し] 理由: 放出率や重力を転送するため — Source/Renderer/Runtime/Renderer.h:967
  - Source/Renderer/Runtime/Renderer.h:967 `float GetParticleEmissionRate()  const { return m_particleSystem.GetEmissionRate(); }`
  - Source/Renderer/Runtime/Renderer.h:968 `void  SetParticleEmissionRate(float v) { m_particleSystem.SetEmissionRate(v); }`
  - Source/Renderer/Runtime/Renderer.h:969 `float GetParticleGravity()       const { return m_particleSystem.GetGravity(); }`
- `Point2` → `MeshCard` [呼び出し] 理由: 2D射影でカードの軸情報を使うため — Source/Renderer/SurfaceCache/MeshCards.cpp:62
  - Source/Renderer/SurfaceCache/MeshCards.cpp:62 `const uint32_t a = card.Axis();`
  - Source/Renderer/SurfaceCache/MeshCards.cpp:63 `const uint32_t u = card.UAxis();`
  - Source/Renderer/SurfaceCache/MeshCards.cpp:64 `const uint32_t v = card.VAxis();`
- `RenderEngine` → `ClusterGpuCulling` [呼び出し] 理由: 初期化とフィードバック読み出しを行うため — Source/Renderer/Runtime/RendererInitialization.cpp:201
  - Source/Renderer/Runtime/RendererInitialization.cpp:201 `if (!m_clusterGpuCulling.Initialize(*m_device, GetBackBufferCount())) {`
  - Source/Renderer/Runtime/RendererPassServices.cpp:387 `m_clusterGpuCulling.IsValid() && m_clusterInstanceBuffer.IsValid() &&`
  - Source/Renderer/Runtime/RendererPassServices.cpp:395 `if (m_clusterGpuCulling.ReadFeedback(backIndex, ClusterGpuCulling::ViewSlotBase(m_frameViewIndex) + ClusterGpuCulling::kMainViewSlot, m_clusterFeedbackScratch))`
- `RenderEngine` → `GpuSoftwareRayTracer` [呼び出し] — Source/Renderer/Runtime/Renderer.h:1227
  - Source/Renderer/Runtime/Renderer.h:1227 `m_gpuSoftwareRayTracer.SetMode(m_settings.swrtUseReSTIR ? SwrtMode::ReSTIR : SwrtMode::Legacy);`
  - Source/Renderer/Runtime/RendererGIBakeStep.cpp:101 `m_gpuSoftwareRayTracer.UpdateScene(m_rayTracingScene, *m_device, *cmdList);`
  - Source/Renderer/Runtime/RendererGIBakeStep.cpp:104 `? m_gpuSoftwareRayTracer.GetBvhGpuAddresses()`
- `RenderEngine` → `RenderPassRegistry` [呼び出し] 理由: 組み込みパス設定と順序取得を任せるため — Source/Renderer/Runtime/Renderer.cpp:550
  - Source/Renderer/Runtime/Renderer.cpp:550 `m_passRegistry.SetBuiltinPasses(builtins);`
  - Source/Renderer/Runtime/Renderer.cpp:552 `m_passRegistry.UseDefaultRenderNodePreset();`
  - Source/Renderer/Runtime/Renderer.h:338 `const std::vector<RenderPassType>& GetRenderPassSequence() const { return m_passRegistry.GetRenderPassSequence(); }`
- `RenderEngine` → `RenderGraph` [呼び出し] 理由: フレーム毎にクリアして実行するため — Source/Renderer/Runtime/RendererFrameGraph.cpp:207
  - Source/Renderer/Runtime/RendererFrameGraph.cpp:207 `m_renderGraph.Clear();`
  - Source/Renderer/Runtime/RendererFrameGraph.cpp:235 `m_renderGraph.Clear();`
  - Source/Renderer/Runtime/RendererFrameGraph.cpp:241 `const bool graphExecuted = m_renderGraph.Execute();`
- `RenderEngine` → `OceanSurfaceHeightField` [呼び出し] 理由: 高さ場の更新と解放を管理するため — Source/Renderer/Runtime/Renderer.cpp:935
  - Source/Renderer/Runtime/Renderer.cpp:935 `if (!m_oceanSurfaceHeights.Update(*m_device, heights, side, originX, originZ, cellSize, m_renderCallCounter)) {`
  - Source/Renderer/Runtime/Renderer.cpp:949 `!m_oceanSurfaceHeights.HasData())) {`
  - Source/Renderer/Runtime/Renderer.cpp:958 `m_oceanSurfaceHeights.Release(*m_device);`
- `RenderEngine` → `AutoExposure` [呼び出し] — Source/Renderer/Runtime/Renderer.h:618
  - Source/Renderer/Runtime/Renderer.h:618 `m_autoExposure.Reset();`
  - Source/Renderer/Runtime/Renderer.h:628 `return (m_settings.autoExposure && m_autoExposure.HasExposure()) ? m_autoExposure.GetExposure()`
  - Source/Renderer/Runtime/Renderer.h:628 `return (m_settings.autoExposure && m_autoExposure.HasExposure()) ? m_autoExposure.GetExposure()`
- `RenderEngine` → `RenderPassBuilderCatalog` [呼び出し] — Source/Renderer/Runtime/Renderer.cpp:476
  - Source/Renderer/Runtime/Renderer.cpp:476 `m_renderPassBuilderCatalog = RenderPassBuilderCatalog::CreateDefault();`
  - Source/Renderer/Runtime/Renderer.cpp:490 `auto builtins = m_renderPassBuilderCatalog.BuildBuiltinSequencePasses(buildContext);`
  - Source/Renderer/Runtime/Renderer.cpp:524 `m_renderPassBuilderCatalog.Build(RenderPassBuilderId::VolumetricCloud, buildContext));`
- `RenderEngine` → `BloomRenderer` [呼び出し] — Source/Renderer/Runtime/RendererGraphicsCommands.cpp:297
  - Source/Renderer/Runtime/RendererGraphicsCommands.cpp:297 `if (m_settings.bloomEnabled && frame && m_bloomRenderer.IsReady()) {`
  - Source/Renderer/Runtime/RendererGraphicsCommands.cpp:298 `bloomActive = m_bloomRenderer.Execute(*cmdList, m_renderTargetPool.GetSceneColorSrv(),`
  - Source/Renderer/Runtime/RendererGraphicsCommands.cpp:329 `cmdList->SetGraphicsRootDescriptorTable(1, bloomActive ? m_bloomRenderer.GetResultSrv()`
- `RenderEngine` → `RayMarchRenderPass` [呼び出し] — Source/Renderer/Runtime/RendererNativeFrame.cpp:177
  - Source/Renderer/Runtime/RendererNativeFrame.cpp:177 `rayMarchDesc.cloudCover = rayMarch->GetCloudCover();`
  - Source/Renderer/Runtime/RendererNativeFrame.cpp:178 `rayMarchDesc.cloudDensity = rayMarch->GetCloudDensity();`
  - Source/Renderer/Runtime/RendererNativeFrame.cpp:179 `rayMarchDesc.debugMode = rayMarch->GetDebugMode();`
- `RenderEngine` → `ContactShadowRenderPass` [生成] — Source/Renderer/Runtime/Renderer.cpp:541
  - Source/Renderer/Runtime/Renderer.cpp:541 `m_contactShadowRenderPasses[0] = std::make_shared<ContactShadowRenderPass>(ContactShadowRenderPass::Stage::Mask);`
  - Source/Renderer/Runtime/Renderer.cpp:542 `m_contactShadowRenderPasses[1] = std::make_shared<ContactShadowRenderPass>(ContactShadowRenderPass::Stage::BlurH);`
  - Source/Renderer/Runtime/Renderer.cpp:543 `m_contactShadowRenderPasses[2] = std::make_shared<ContactShadowRenderPass>(ContactShadowRenderPass::Stage::BlurV);`
- `RenderEngine` → `FoamSpriteRenderPass` [生成] — Source/Renderer/Runtime/Renderer.cpp:1039
  - Source/Renderer/Runtime/Renderer.cpp:1039 `m_foamSpriteRenderPass = std::make_shared<FoamSpriteRenderPass>();`
  - Source/Renderer/Runtime/Renderer.cpp:1073 `m_foamSpriteRenderPass = std::make_shared<FoamSpriteRenderPass>();`
- `PassNode` → `ResourceHandle` [所有/コンポーネント] 理由: パスの深度出力をハンドル値で持つため — Source/Renderer/RenderGraph/RenderGraph.h:252
  - Source/Renderer/RenderGraph/RenderGraph.h:252 `ResourceHandle depthTarget`
- `PhaseCompletionNodeEntry` → `RenderPassRequirements` [所有/コンポーネント] 理由: ノード実行条件を登録項目に同梱するため — Source/Renderer/Passes/Core/RenderPassRegistry.h:78
  - Source/Renderer/Passes/Core/RenderPassRegistry.h:78 `RenderPassRequirements requirements`
- `RenderEngine` → `AerialPerspectiveRenderPass` [生成] — Source/Renderer/Runtime/Renderer.cpp:548
  - Source/Renderer/Runtime/Renderer.cpp:548 `m_aerialPerspectiveRenderPass = std::make_shared<AerialPerspectiveRenderPass>();`
- `RenderEngine` → `CrowdRenderPass` [生成] — Source/Renderer/Runtime/Renderer.cpp:537
  - Source/Renderer/Runtime/Renderer.cpp:537 `m_crowdRenderPass = std::make_shared<CrowdRenderPass>();`
- `RenderEngine` → `FluidBackdropCopyRenderPass` [生成] — Source/Renderer/Runtime/RendererPassSequence.cpp:484
  - Source/Renderer/Runtime/RendererPassSequence.cpp:484 `m_fluidBackdropCopyRenderPass = std::make_shared<FluidBackdropCopyRenderPass>();`
- `RenderEngine` → `FluidDebugParticlesRenderPass` [生成] — Source/Renderer/Runtime/Renderer.cpp:534
  - Source/Renderer/Runtime/Renderer.cpp:534 `m_fluidDebugParticlesRenderPass = std::make_shared<FluidDebugParticlesRenderPass>();`
- `RenderEngine` → `FoamThicknessRenderPass` [生成] — Source/Renderer/Runtime/Renderer.cpp:1045
  - Source/Renderer/Runtime/Renderer.cpp:1045 `m_foamThicknessRenderPass = std::make_shared<FoamThicknessRenderPass>(m_foamSpriteRenderPass);`
- `RenderEngine` → `FxaaRenderPass` [生成] — Source/Renderer/Runtime/RendererPostProcessPasses.cpp:129
  - Source/Renderer/Runtime/RendererPostProcessPasses.cpp:129 `static std::shared_ptr<FxaaRenderPass> s_fxaaPass = std::make_shared<FxaaRenderPass>();`
- `RenderEngine` → `LensFlareRenderPass` [生成] — Source/Renderer/Runtime/RendererPostProcessPasses.cpp:114
  - Source/Renderer/Runtime/RendererPostProcessPasses.cpp:114 `static std::shared_ptr<LensFlareRenderPass> s_lensFlarePass = std::make_shared<LensFlareRenderPass>();`
- `RenderEngine` → `LightShaftRenderPass` [生成] — Source/Renderer/Runtime/RendererPostProcessPasses.cpp:100
  - Source/Renderer/Runtime/RendererPostProcessPasses.cpp:100 `static std::shared_ptr<LightShaftRenderPass> s_lightShaftPass = std::make_shared<LightShaftRenderPass>();`
- `RenderEngine` → `MeshShaderRenderPass` [生成] — Source/Renderer/Runtime/Renderer.cpp:527
  - Source/Renderer/Runtime/Renderer.cpp:527 `m_meshShaderRenderPass = std::make_shared<MeshShaderRenderPass>();`
- `RenderEngine` → `SmokeVolumeSim` [呼び出し] 理由: 煙の設定・状態を薄く転送するため — Source/Renderer/Runtime/Renderer.h:882
  - Source/Renderer/Runtime/Renderer.h:882 `void  SetSmokeEmitter(float x, float y, float z, float radius) { m_smokeSim.SetEmitter(x, y, z, radius); }`
  - Source/Renderer/Runtime/Renderer.h:883 `void  SetSmokeEmitterActive(bool active) { m_smokeSim.SetEmitterActive(active); }`
  - Source/Renderer/Runtime/Renderer.h:884 `bool  GetSmokeEmitterActive() const { return m_smokeSim.IsEmitterActive(); }`
- `RenderEngine` → `FluidHeightfieldSim` [呼び出し] 理由: グリッド設定をシミュへ転送するため — Source/Renderer/Runtime/Renderer.h:794
  - Source/Renderer/Runtime/Renderer.h:794 `void  SetFluidGridOrigin(float x, float z)                 { m_fluidSim.SetGridOrigin(x, z); }`
  - Source/Renderer/Runtime/Renderer.h:795 `void  SetFluidCellSize(float cellSize)                     { m_fluidSim.SetCellSize(cellSize); }`
  - Source/Renderer/Runtime/Renderer.h:796 `void  SetFluidGridCount(uint32_t countX, uint32_t countZ)  { m_fluidSim.SetGridCount(countX, countZ); }`
- `RenderEngine` → `WaterFogSheet` [呼び出し] — Source/Renderer/Runtime/Renderer.h:909
  - Source/Renderer/Runtime/Renderer.h:909 `const WaterFogSheet::Settings& GetWaterFogSettings() const { return m_waterFogSheet.GetSettings(); }`
  - Source/Renderer/Runtime/Renderer.h:910 `void  SetWaterFogSettings(const WaterFogSheet::Settings& s) { m_waterFogSheet.SetSettings(s); }`
  - Source/Renderer/Runtime/Renderer.h:911 `WaterFogSheet::Stats GetWaterFogStats() const { return m_waterFogSheet.GetStats(); }`
- `AxisRange` → `OccupancyBitGrid` [呼び出し] 理由: 範囲走査中に占有を判定しグリッド寸法を検証する — Source/Renderer/Voxel/SimGridSolidMask.cpp:38
  - Source/Renderer/Voxel/SimGridSolidMask.cpp:38 `if (occupancy.Test(x, y, z))`
  - Source/Renderer/Voxel/SimGridSolidMask.cpp:62 `if (occupancy.DimX() != voxelDesc.dimX || occupancy.DimY() != voxelDesc.dimY ||`
  - Source/Renderer/Voxel/SimGridSolidMask.cpp:62 `if (occupancy.DimX() != voxelDesc.dimX || occupancy.DimY() != voxelDesc.dimY ||`
- `ScreenPoint` → `WindParticleSystem` [呼び出し] 理由: 画像化のため粒子数・軌跡数・速度を読んで色と点を作る — Source/Renderer/Voxel/WindParticleImage.cpp:69
  - Source/Renderer/Voxel/WindParticleImage.cpp:69 `for (uint32_t i = 0; i < particles.Count(); ++i) {`
  - Source/Renderer/Voxel/WindParticleImage.cpp:70 `const uint32_t trailCount = particles.TrailCount(i);`
  - Source/Renderer/Voxel/WindParticleImage.cpp:75 `SpeedColor(particles.Speed(i), referenceSpeed, color);`
- `RenderEngine` → `CrowdSystem` [呼び出し] — Source/Renderer/Runtime/Renderer.cpp:565
  - Source/Renderer/Runtime/Renderer.cpp:565 `m_crowdSystem.Shutdown();`
  - Source/Renderer/Runtime/RendererFrameGraph.cpp:304 `if (GetCrowdEnabled() && m_crowdSystem.IsInitialized()) {`
  - Source/Renderer/Runtime/RendererFrameGraph.cpp:306 `if (!m_crowdSystem.Update(m_deltaTime, crowdError)) {`
- `RenderEngine` → `CloudNoiseTextures` [呼び出し] — Source/Renderer/Runtime/RendererPassToggles.cpp:112
  - Source/Renderer/Runtime/RendererPassToggles.cpp:112 `if (!noise.IsInitialized() && !noise.Initialize(*m_device, m_srvAllocator)) {`
  - Source/Renderer/Runtime/RendererPassToggles.cpp:112 `if (!noise.IsInitialized() && !noise.Initialize(*m_device, m_srvAllocator)) {`
  - Source/Renderer/Runtime/RendererPassToggles.cpp:115 `noise.Tick(m_volumetricCloudRenderPass->GetNoiseMode() == CloudNoiseMode::Texture);`
- `Job` → `ProjectedWindField` [生成] 理由: ジョブ内で結果の風場を作るため — Source/Renderer/Voxel/AsyncWindowProjection.cpp:28
  - Source/Renderer/Voxel/AsyncWindowProjection.cpp:28 `result.field = std::make_unique<ProjectedWindField>(*result.basis, window->sdf, window->desc, windowSettings.wind);`
  - Source/Renderer/Voxel/AsyncWindowProjection.cpp:30 `result.field = std::make_unique<ProjectedWindField>(window->occupancy, window->sdf, window->desc, windowSettings,`
- `RayResult` → `VoxelCloudFields` [呼び出し] 理由: レイマーチ前に fields.Empty() で早期終了判定するため — Source/Renderer/Clouds/VoxelCloudMarcher.cpp:226
  - Source/Renderer/Clouds/VoxelCloudMarcher.cpp:226 `if (!fields.Empty()) {`
- `CrowdCullInputs` → `CrowdVatGpuAsset` [参照 (弱/アセット)] 理由: カリングがLOD範囲等のアセット情報を読むため非所有で渡す — Source/Renderer/Crowd/CrowdGpuCuller.h:31
  - Source/Renderer/Crowd/CrowdGpuCuller.h:31 `CrowdVatGpuAsset asset`
- `MolecularStepParamsGpu` → `WindGustParamsGpu` [所有/コンポーネント] 理由: GPU定数にガスト構造体をそのまま含めるため — Source/Renderer/ParticleCharacter/GpuMolecularBodyStepper.h:48
  - Source/Renderer/ParticleCharacter/GpuMolecularBodyStepper.h:48 `Voxel::WindGustParamsGpu gust`
- `SweptSphereCollider` → `IParticleCollider` [継承] 理由: コライダを共通インターフェースで差し替え可能にするため — Source/Renderer/ParticleCharacter/ParticleColliders.h:16
  - Source/Renderer/ParticleCharacter/ParticleColliders.h:16 ``
- `RenderEngine` → `DynamicWindSources` [呼び出し] — Source/Renderer/Runtime/RendererFrameGraph.cpp:261
  - Source/Renderer/Runtime/RendererFrameGraph.cpp:261 `m_dynamicWind.Advance(m_deltaTime);`
- `RenderEngine` → `GpuIsoSurfaceExtractor` [呼び出し] — Source/Renderer/Runtime/Renderer.cpp:1141
  - Source/Renderer/Runtime/Renderer.cpp:1141 `if (!extractor->Initialize(*m_device, kSmokeMaxTriangles, kSmokeMaxTriangles * 3 + 2, error)) {`
- `RenderEngine` → `GpuIsoSurfaceExtractor` [生成] — Source/Renderer/Runtime/Renderer.cpp:1139
  - Source/Renderer/Runtime/Renderer.cpp:1139 `auto extractor = std::make_unique<Fluid::GpuIsoSurfaceExtractor>();`
- `RenderEngine` → `DynamicWindSources` [所有/コンポーネント] — Source/Renderer/Runtime/Renderer.h:1426
  - Source/Renderer/Runtime/Renderer.h:1426 `DynamicWindSources m_dynamicWind`
- `RenderEngine` → `CrowdSystem` [所有/コンポーネント] — Source/Renderer/Runtime/Renderer.h:1439
  - Source/Renderer/Runtime/Renderer.h:1439 `Crowd::CrowdSystem m_crowdSystem`
- `RenderEngine` → `FluidHeightfieldSim` [所有/コンポーネント] — Source/Renderer/Runtime/Renderer.h:1423
  - Source/Renderer/Runtime/Renderer.h:1423 `FluidHeightfieldSim m_fluidSim`
- `RenderEngine` → `SmokeVolumeSim` [所有/コンポーネント] — Source/Renderer/Runtime/Renderer.h:1425
  - Source/Renderer/Runtime/Renderer.h:1425 `SmokeVolumeSim m_smokeSim`
- `RenderEngine` → `VoxelWindFieldBinding` [所有/コンポーネント] — Source/Renderer/Runtime/Renderer.h:1427
  - Source/Renderer/Runtime/Renderer.h:1427 `VoxelWindFieldBinding m_voxelWind`
- `RenderEngine` → `CommandList` [呼び出し] 理由: フレーム描画のコマンドを直接積むため — Source/Renderer/Runtime/RendererBootFrame.cpp:68
  - Source/Renderer/Runtime/RendererBootFrame.cpp:68 `cmdList->OMSetRenderTargets(1, &rtvHandle, FALSE, nullptr);`
  - Source/Renderer/Runtime/RendererBootFrame.cpp:69 `cmdList->RSSetViewports(1, &m_viewport);`
  - Source/Renderer/Runtime/RendererBootFrame.cpp:70 `cmdList->RSSetScissorRects(1, &m_scissorRect);`
- `ClusterVertexRaster` → `CommandList` [呼び出し] 理由: バリアやPSO設定を直接コマンドリストへ積むため — Source/Renderer/VirtualGeometry/ClusterVertexRaster.cpp:451
  - Source/Renderer/VirtualGeometry/ClusterVertexRaster.cpp:451 `cmdList->ResourceBarrier(1, &barrier);`
  - Source/Renderer/VirtualGeometry/ClusterVertexRaster.cpp:639 `cmdList->SetComputeRootSignature(m_cullRootSignature.Get());`
  - Source/Renderer/VirtualGeometry/ClusterVertexRaster.cpp:640 `cmdList->SetPipelineState(m_cullPso.Get());`
- `ViewSlotResources` → `Resource` [参照 (弱/アセット)] 理由: 新RHIハンドルと並行して従来Resourceを持ち移行互換を保つため — Source/Renderer/VirtualGeometry/ClusterGpuCulling.h:154
  - Source/Renderer/VirtualGeometry/ClusterGpuCulling.h:154 `Resource visibleCompat`
  - Source/Renderer/VirtualGeometry/ClusterGpuCulling.h:160 `Resource counterCompat`
  - Source/Renderer/VirtualGeometry/ClusterGpuCulling.h:164 `Resource argsCompat`
- `RenderEngine` → `Resource` [呼び出し] — Source/Renderer/Runtime/RendererGraphicsCommands.cpp:395
  - Source/Renderer/Runtime/RendererGraphicsCommands.cpp:395 `cmdList->Get()->CopyResource(transmissionCopy.Get(), sceneColor.Get());`
  - Source/Renderer/Runtime/RendererGraphicsCommands.cpp:395 `cmdList->Get()->CopyResource(transmissionCopy.Get(), sceneColor.Get());`
  - Source/Renderer/Runtime/RendererGraphicsCommands.cpp:418 `if (!history.IsValid()) {`
- `Dx12SBT` → `Resource` [所有/コンポーネント] 理由: RayGen/Miss/HitGroup の各テーブルを Resource で所有するため。 — Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.h:188
  - Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.h:188 `Resource rayGenTable`
  - Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.h:189 `Resource missTable`
  - Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.h:190 `Resource hitGroupTable`
- `CullParamsGpu` → `IRhiDevice` [呼び出し] 理由: カリングCSのシェーダとパイプラインをRHI経由で作るため — Source/Renderer/Crowd/CrowdGpuCuller.cpp:112
  - Source/Renderer/Crowd/CrowdGpuCuller.cpp:112 `if (!device.CreateRhiShaderModule(shaderDesc).IsValid())`
  - Source/Renderer/Crowd/CrowdGpuCuller.cpp:121 `const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);`
  - Source/Renderer/Crowd/CrowdGpuCuller.cpp:127 `outBindable = device.GetBindablePipelineHandle(pipeline);`
- `HzbLevelParamsGpu` → `IRhiDevice` [呼び出し] 理由: HZBダウンサンプルCSをRHI経由で生成するため — Source/Renderer/Culling/GpuHzbBuilder.cpp:56
  - Source/Renderer/Culling/GpuHzbBuilder.cpp:56 `if (!device.CreateRhiShaderModule(shaderDesc).IsValid())`
  - Source/Renderer/Culling/GpuHzbBuilder.cpp:65 `const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);`
  - Source/Renderer/Culling/GpuHzbBuilder.cpp:71 `outBindable = device.GetBindablePipelineHandle(pipeline);`
- `IsoParamsGpu` → `IRhiDevice` [呼び出し] 理由: シェーダとコンピュートパイプラインをデバイス経由で作るため — Source/Renderer/Fluid/GpuIsoSurfaceExtractor.cpp:54
  - Source/Renderer/Fluid/GpuIsoSurfaceExtractor.cpp:54 `if (!device.CreateRhiShaderModule(shaderDesc).IsValid())`
  - Source/Renderer/Fluid/GpuIsoSurfaceExtractor.cpp:63 `const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);`
  - Source/Renderer/Fluid/GpuIsoSurfaceExtractor.cpp:69 `outBindable = device.GetBindablePipelineHandle(pipeline);`
- `SurfaceCacheSunParamsGpu` → `IRhiDevice` [呼び出し] 理由: 同ファイルの生成処理でデバイスAPIを呼ぶ — Source/Renderer/SurfaceCache/GpuSurfaceCacheSunLighter.cpp:56
  - Source/Renderer/SurfaceCache/GpuSurfaceCacheSunLighter.cpp:56 `if (!device.CreateRhiShaderModule(shaderDesc).IsValid())`
  - Source/Renderer/SurfaceCache/GpuSurfaceCacheSunLighter.cpp:65 `const RhiPipelineHandle pipeline = device.CreateRhiComputePipeline(pipelineDesc);`
  - Source/Renderer/SurfaceCache/GpuSurfaceCacheSunLighter.cpp:71 `outBindable = device.GetBindablePipelineHandle(pipeline);`
- `FrameContext` → `Resource` [所有/コンポーネント] 理由: フレーム毎の定数バッファを所有するため — Source/Renderer/Frame/RendererFrameCoordinator.h:18
  - Source/Renderer/Frame/RendererFrameCoordinator.h:18 `Resource cameraCB`
  - Source/Renderer/Frame/RendererFrameCoordinator.h:22 `Resource boneCB`
- `RhiRenderPassDesc` → `RhiAttachmentDesc` [参照 (弱/アセット)] 理由: パスがカラー/深度の出力先を記述するため — Source/Renderer/RHI/RhiTypes.h:475
  - Source/Renderer/RHI/RhiTypes.h:475 `RhiAttachmentDesc colorAttachments`
  - Source/Renderer/RHI/RhiTypes.h:477 `RhiAttachmentDesc depthStencilAttachment`
- `GPUItem` → `Resource` [所有/コンポーネント] 理由: GPU項目が頂点/インデックス資源を所有するため — Source/Renderer/Scene/MeshBuffer.h:18
  - Source/Renderer/Scene/MeshBuffer.h:18 `Resource vb`
  - Source/Renderer/Scene/MeshBuffer.h:19 `Resource ib`
- `GPUItem` → `Resource` [所有/コンポーネント] 理由: GPU項目が頂点/インデックス資源を所有するため — Source/Renderer/Scene/SkinnedMeshBuffer.h:17
  - Source/Renderer/Scene/SkinnedMeshBuffer.h:17 `Resource vb`
  - Source/Renderer/Scene/SkinnedMeshBuffer.h:18 `Resource ib`
- `Dx12AccelStruct` → `Resource` [所有/コンポーネント] 理由: 加速構造体の実体を Resource 値メンバとして所有するため。 — Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.h:178
  - Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.h:178 `Resource buffer`
- `VulkanRhiResource` → `RhiExtent3D` [所有/コンポーネント] 理由: リソースが画像の寸法を値メンバとして持つため — Source/Renderer/Backends/Vulkan/VulkanGraphicsDevice.h:254
  - Source/Renderer/Backends/Vulkan/VulkanGraphicsDevice.h:254 `RhiExtent3D extent`
- `Mip` → `Resource` [所有/コンポーネント] 理由: 各ミップ段が自分のテクスチャを値で所有するため — Source/Renderer/Passes/PostProcess/BloomRenderer.h:58
  - Source/Renderer/Passes/PostProcess/BloomRenderer.h:58 `Resource texture`
- `OffsetTableSlot` → `Resource` [参照 (弱/アセット)] 理由: ハンドルと併せて旧Resourceへ参照を持つ — Source/Renderer/VirtualGeometry/ClusterPagePool.h:137
  - Source/Renderer/VirtualGeometry/ClusterPagePool.h:137 `Resource compat`
- `UploadRing` → `Resource` [参照 (弱/アセット)] 理由: アップロードバッファのハンドルと旧Resourceを併存させる — Source/Renderer/VirtualGeometry/ClusterPagePool.h:129
  - Source/Renderer/VirtualGeometry/ClusterPagePool.h:129 `Resource compat`
- `Buffer` → `Resource` [参照 (弱/アセット)] 理由: D3D12リソースをポインタで指すため — Source/Renderer/VirtualGeometry/ClusterVertexRaster.h:88
  - Source/Renderer/VirtualGeometry/ClusterVertexRaster.h:88 `Resource resource`
- `FrameContext` → `CommandAllocator` [所有/コンポーネント] 理由: フレーム単位でアロケータを持つため — Source/Renderer/Frame/RendererFrameCoordinator.h:17
  - Source/Renderer/Frame/RendererFrameCoordinator.h:17 `CommandAllocator cmdAllocator`

## 関係する指摘

- [中] Renderer から Common への依存は、決まりで許可されていない (3 本) — 例: SurfaceTriangle→Pcg32 / RenderEngine→GIBakeStatus / RenderEngine→SsaoStabilitySettings
- [中] Renderer から 基盤ユーティリティ への依存は、決まりで許可されていない (4 本) — 例: RenderEngine→InitTaskScheduler / RenderEngine→MainThreadTaskPump / Job→JobCounter
- [中] Renderer から レンダラー中核リソース・シーン への依存は、決まりで許可されていない (113 本) — 例: RenderEngine→RenderTargetPool / RenderEngine→IrradianceProbeGrid / RenderEngine→LightSystem
- [中] Renderer から RenderGraph とレンダーパス への依存は、決まりで許可されていない (38 本) — 例: RenderEngine→RenderPassRegistry / RenderEngine→RenderGraph / RenderEngine→OceanSurfaceHeightField
- [中] Renderer から GPU/CPU シミュレーション・ボクセル への依存は、決まりで許可されていない (28 本) — 例: RenderEngine→SmokeVolumeSim / RenderEngine→FluidHeightfieldSim / RenderEngine→WaterFogSheet
- [中] Renderer から RHI・バックエンド への依存は、決まりで許可されていない (32 本) — 例: RenderEngine→CommandList / ClusterVertexRaster→CommandList / ViewSlotResources→Resource

## やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

## セグメントの決まり

- Renderer (seg.renderer):  依存してよい先 = (未設定)
- Common (seg.common):  依存してよい先 = (未設定)
- 基盤ユーティリティ (seg.foundation): 数学型、ジョブシステム、起動タスクスケジューラ、計測タイマーなど、描画にも App にも依存しない共通部品。 依存してよい先 = (未設定)
- レンダラー中核リソース・シーン (seg.render-core): PSO キャッシュ、レンダーターゲット、メッシュ/テクスチャ/マテリアル、ライト・スカイ・IBL、アニメーション、レイトレーシング、GI、Virtual Geometry、Virtual Shadow、SurfaceCache、ジオメトリ処理などパスから使われる描画資源と機能。 依存してよい先 = 基盤ユーティリティ, DXC シェーダコンパイラ API, RHI・バックエンド
- RenderGraph とレンダーパス (seg.render-graph): RenderGraph、パス契約、パスレジストリ、GBuffer/ライティング/ポスト/流体/空などの各 RenderPass 実装。 依存してよい先 = 基盤ユーティリティ, RHI・バックエンド, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル
- GPU/CPU シミュレーション・ボクセル (seg.render-sim): ボクセル/風、流体・煙、群衆(VAT)、パーティクルキャラクター、雲ボクセルなど描画パスに素材を供給する計算モジュール。 依存してよい先 = 基盤ユーティリティ, RHI・バックエンド, レンダラー中核リソース・シーン
- RHI・バックエンド (seg.rhi): GraphicsDevice/RhiDevice の抽象と DX12/DX11/Vulkan/OpenGL 各バックエンド実装、コマンドエンコーダ、ディスクリプタ、スワップチェーン。 依存してよい先 = 基盤ユーティリティ, DXC シェーダコンパイラ API

## 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 結果

コードは変えていない。6 件とも、Work Hub が heuristic で付けた「Renderer」「Common」セグメント (review-map.json の segments に無い) にクラスが入っていたための誤検知で、依存の向き自体は決まりの範囲に収まる。コミット 4c0a1c2 / 85fdbd0 の pins と、2026-12-03 15:48 に出し直された graph.json で、ほとんどのクラスはすでに正しいセグメントに入っていた。

確かめ方: 保存済みの `D:/AI/work-hub/data/review/SasamiRenderer-0aaaa2c7/graph.json` (15:48) に今の review-map.json の pins と `annotate.apply` を当て直した (`review-map-segment-pins.py` と同じ手順)。

- f.segv.seg.renderer|seg.common (3 本): 誤検知。Pcg32 / GIBakeStatus / SsaoStabilitySettings が heuristic の seg.common に入っていた。出し直し後は seg.common のクラスが 0 個で、指摘は出ない。
- f.segv.seg.renderer|seg.foundation (4 本): 誤検知。RenderEngine は pins で seg.render-runtime (`.claude/review-map.json:623`)、Job は seg.render-sim 側に入り、render-runtime / render-sim から foundation は許可されている。指摘は出ない。
- f.segv.seg.renderer|seg.render-core (113 本): 誤検知。元側 (RenderEngine、自己テストの Checker / CheckState、Point2 など) が seg.render-runtime か seg.render-core に入り、許可された組か同じセグメント内になった。指摘は出ない。
- f.segv.seg.renderer|seg.render-graph (38 本): 誤検知。直した。15:48 の graph でも、新しく足された `SwrtReSTIRLightingRenderPass` (`Source/Renderer/Passes/Lighting/SwrtReSTIRLightingRenderPass.h:13`、IRenderPass 実装) だけが pins も Claude の割り当ても無く seg.renderer に残り、RenderGraphBuilder / RenderPassContextView / IRenderPass への 3 本で指摘が出ていた。`.claude/review-map.json:667` に seg.render-graph として pin を足した。これで RenderEngine → SwrtReSTIRLightingRenderPass の f.segv.seg.render-runtime|seg.renderer も消える。
- f.segv.seg.renderer|seg.render-sim (28 本): 誤検知。RenderEngine (render-runtime) から render-sim は許可、Job / RayResult / ScreenPoint などは render-sim 内になった。指摘は出ない。
- f.segv.seg.renderer|seg.rhi (32 本): 誤検知。元側が render-runtime / render-core / render-sim / rhi に入り、どれも rhi への依存が許可されている。指摘は出ない。

出し直し後に残るセグメント違反は f.segv.seg.render-graph|seg.render-runtime (パスが RendererFrameCoordinator を参照、6 本) と f.segv.seg.render-sim|seg.app-framework (WaterFogSheet → WindTapGesture::Settings、1 本) の 2 件で、このタスクの対象外。対象のクラス同士でも、AutoExposure / BloomRenderer / CrowdRenderPass / RayMarchRenderPass / SWRTExecutor から `FrameContext` (seg.render-runtime) への線は許可外のまま残る。上の関係の一覧には無い向きで、前者の指摘に含まれる。

`.claude/scenarios/review-map-segment-pins.py` に項目 6 (Renderer / Common の依存違反とクラスが無い) を足した。項目 2 は graph.json を出し直すと元の 9 件の指摘 id が無くなり、対象 0 本で NG になっていた。そのときは同じ範囲 (Sample/ と Source/Application/ から外部以外へ出る線、今の graph で 3289 本) をすべて調べるようにした。項目 6 では SwrtReSTIRLightingRenderPass がグラフにあり seg.render-graph に入っていることも見る。

## 動作確認

- `python .claude/scenarios/review-map-segment-pins.py` を流す。全行 OK、終了コード 0。項目 6 が OK で、最後の「残りのセグメント違反」に seg.renderer / seg.common を含む id が無いこと。
- Work Hub のレビュー地図で「構造を読む」をやり直し、f.segv.seg.renderer|* と f.segv.seg.render-runtime|seg.renderer の指摘が出ないこと (ここでは未実施)。
- ビルド: ソースは変えていないので不要。

## 動作確認の結果

2026-12-03 に確認した。

- `python .claude/scenarios/review-map-segment-pins.py`: 終了コード 0、0.4 秒。項目 1〜6 がすべて OK で、PASS が出た。残りのセグメント違反は `f.segv.seg.render-graph|seg.render-runtime` と `f.segv.seg.render-sim|seg.app-framework` の 2 件だけだった。seg.renderer / seg.common を含む id は無い。
- `.claude/review-map.json:667` に `SwrtReSTIRLightingRenderPass` → `seg.render-graph` の pin がある (コミット b1491cc)。`Source/Renderer/Passes/Lighting/SwrtReSTIRLightingRenderPass.h:13` は `IRenderPass` を実装しているので、この割り当ては妥当。RenderEngine の pin は `.claude/review-map.json:623` で seg.render-runtime になっている。
- `git diff --stat 4c0a1c2~1 HEAD -- Source Sample` は空で、ソースは変わっていない。ビルドの確認は要らない。
- 作業ツリーには、別のセッションが加えた未コミットの review-map.json の変更 (CameraCBData、BufferGuard、FrameConstantRing の 3 行) がある。この状態でもシナリオは PASS した。

ユーザーに確かめてほしいこと: Work Hub のレビュー地図で「構造を読む」をやり直し、`f.segv.seg.renderer|*` と `f.segv.seg.render-runtime|seg.renderer` の指摘が出ないかを見てほしい。保存済みの graph.json は出し直すまで変わらないので、確認のセッションからは確かめられない。
