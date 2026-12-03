---
title: [レビュー] 依存違反: エディタ・デバッグツール から出る依存 (2 件)
status: done
agent: claude
model: claude-opus-5-5
auto: true
priority: 2
created: 2026-12-02
updated: 2026-12-03
source: Work Hub レビュー地図 (2026-12-02T00:51:18+09:00)
review_nodes: cpp:SasamiEngine::Application::Debug::WindEffectsOverlay, cpp:SasamiEngine::Application::Debug::BakeErrors, cpp:SasamiEngine::Application::Debug::SmokeSurfaceOverlay, cpp:SasamiEngine::Application::Debug::ParticleCharacterOverlay, cpp:SasamiEngine::Application::Debug::VoxelOccupancyViewer, cpp:SasamiEngine::Application::Debug::VoxelWindFluidLink, cpp:SasamiEngine::Application::Debug::IsoSurfaceSceneMeshes, cpp:SasamiEngine::Application::Debug::ParticleCharacterSceneMesh, cpp:SasamiEngine::Application::Debug::SurfaceCacheCommandState, cpp:SasamiEngine::Application::Debug::VoxelStreamOverlay, cpp:SasamiEngine::Application::Debug::LightmapSceneBuild, cpp:SasamiEngine::Application::Debug::MotionCommandState, cpp:SasamiEngine::Application::Debug::ParticleCharacterModel, cpp:SasamiEngine::Application::Internal::RendererAccess, cpp:SasamiEngine::Application::Debug::WindFlowOverlay, cpp:SasamiEngine::Application::Debug::XorShift32, cpp:SasamiEngine::Application::Editor::EditorSceneEditor, cpp:SasamiEngine::Renderer::Runtime::RenderEngine, cpp:SasamiEngine::Renderer::Lightmap::LightmapAtlasLayout, cpp:SasamiEngine::Renderer::Lightmap::LightmapTexelBakeSettings, cpp:SasamiEngine::Renderer::Lightmap::LightmapUnwrapSettings, cpp:SasamiEngine::Renderer::Anim::BvhImportSettings, cpp:SasamiEngine::Renderer::ParticleCharacter::SampleEliminationStats, cpp:SasamiEngine::Renderer::ParticleCharacter::SurfaceSampleSet, cpp:SasamiEngine::Renderer::ParticleCharacter::MolecularBodySettings, cpp:SasamiEngine::Renderer::ParticleCharacter::ParticleCollisionSettings, cpp:SasamiEngine::Renderer::ParticleCharacter::ParticleCollisionStats, cpp:SasamiEngine::Renderer::Voxel::OccupancyImage
review_findings: f.segv.seg.app-tools|seg.application, f.segv.seg.app-tools|seg.renderer
---

## 背景

同じセグメントから出る依存違反を束ねた。元側のコードを 1 回読んで、まとめて直す。

関係する指摘の 1 件ごとに、結果 (直した / 誤検知 / 見送り) と理由を本文に書く。

## 対象のクラス

- `WindEffectsOverlay` (セグメント: エディタ・デバッグツール / 役割: 風による煙・炎・花びらの効果統括) — Source/Application/Debug/WindEffectsOverlay.h:74
- `BakeErrors` (セグメント: エディタ・デバッグツール / 役割: 群衆デバッグコマンド群の実装単位) — Source/Application/Debug/RemoteControl/DebugCrowdCommands.cpp:79
- `SmokeSurfaceOverlay` (セグメント: エディタ・デバッグツール / 役割: GPU煙シムのライブ等値面表示) — Source/Application/Debug/SmokeSurfaceOverlay.h:29
- `ParticleCharacterOverlay` (セグメント: エディタ・デバッグツール / 役割: 粒子キャラクターのデバッグ表示と操作) — Source/Application/Debug/ParticleCharacterOverlay.h:67
- `VoxelOccupancyViewer` (セグメント: エディタ・デバッグツール / 役割: ボクセル占有の ImGui ビューア) — Source/Application/Debug/VoxelOccupancyViewer.h:26
- `VoxelWindFluidLink` (セグメント: エディタ・デバッグツール / 役割: 投影風を流体シムへ渡す橋渡し) — Source/Application/Debug/VoxelWindFluidLink.h:22
- `IsoSurfaceSceneMeshes` (セグメント: エディタ・デバッグツール / 役割: 炎・煙等値面をシーンメッシュ化) — Source/Application/Debug/IsoSurfaceSceneMeshes.h:33
- `ParticleCharacterSceneMesh` (セグメント: エディタ・デバッグツール / 役割: 粒子体をシーンメッシュとして描画) — Source/Application/Debug/ParticleCharacterSceneMesh.h:27
- `SurfaceCacheCommandState` (セグメント: エディタ・デバッグツール / 役割: SurfaceCache デバッグコマンドの状態) — Source/Application/Debug/RemoteControl/DebugSurfaceCacheCommands.cpp:34
- `VoxelStreamOverlay` (セグメント: エディタ・デバッグツール / 役割: ボクセルチャンクストリーム管理オーバーレイ) — Source/Application/Debug/VoxelStreamOverlay.h:19
- `LightmapSceneBuild` (セグメント: エディタ・デバッグツール / 役割: lightmap コマンドの状態と実装単位) — Source/Application/Debug/RemoteControl/DebugLightmapCommands.cpp:32
- `MotionCommandState` (セグメント: エディタ・デバッグツール / 役割: anim.bvh/anim.text の状態) — Source/Application/Debug/RemoteControl/DebugAnimCommands.cpp:274
- `ParticleCharacterModel` (セグメント: エディタ・デバッグツール / 役割: パーティクルキャラの共有モデル) — Source/Application/Debug/ParticleCharacterModel.h:19
- `RendererAccess` (セグメント: Application / 役割: アプリからレンダラー内部への内部アクセサ) — Source/Application/Internal/RendererAccess.h:11
- `WindFlowOverlay` (セグメント: エディタ・デバッグツール / 役割: 風トレーサー粒子の表示と風場構築) — Source/Application/Debug/WindFlowOverlay.h:66
- `XorShift32` (セグメント: エディタ・デバッグツール / 役割: 風粒子GPU検証用の補助乱数) — Source/Application/Debug/WindParticleGpuCheck.cpp:37
- `EditorSceneEditor` (セグメント: エディタ・デバッグツール / 役割: エディタでのオブジェクト追加・複製・削除) — Source/Application/Editor/EditorSceneEditor.h:27
- `RenderEngine` (セグメント: Renderer / 役割: レンダラー本体の統括) — Source/Renderer/Runtime/Renderer.h:139
- `LightmapAtlasLayout` (セグメント: Renderer / 役割: ライトマップアトラス配置結果) — Source/Renderer/Lightmap/LightmapUnwrap.h:60
- `LightmapTexelBakeSettings` (セグメント: Renderer / 役割: テクセル位置ベイク設定) — Source/Renderer/Lightmap/LightmapTexelBake.h:22
- `LightmapUnwrapSettings` (セグメント: Renderer / 役割: xatlas UV2生成設定) — Source/Renderer/Lightmap/LightmapUnwrap.h:23
- `BvhImportSettings` (セグメント: Renderer / 役割: BVH読込設定) — Source/Renderer/Animation/BvhLoader.h:11
- `SampleEliminationStats` (セグメント: Renderer / 役割: サンプル除去の統計) — Source/Renderer/ParticleCharacter/SampleElimination.h:10
- `SurfaceSampleSet` (セグメント: Renderer / 役割: 表面サンプル集合) — Source/Renderer/ParticleCharacter/SurfaceSampleSet.h:23
- `MolecularBodySettings` (セグメント: Renderer / 役割: 分子ボディ設定) — Source/Renderer/ParticleCharacter/MolecularBody.h:12
- `ParticleCollisionSettings` (セグメント: Renderer / 役割: 粒子衝突設定) — Source/Renderer/ParticleCharacter/MolecularBody.h:48
- `ParticleCollisionStats` (セグメント: Renderer / 役割: 粒子衝突統計) — Source/Renderer/ParticleCharacter/MolecularBody.h:58
- `OccupancyImage` (セグメント: Renderer / 役割: 占有グリッドのグレースケール画像) — Source/Renderer/Voxel/OccupancyImage.h:31

## 対象の関係

- `WindEffectsOverlay` → `RendererAccess` [呼び出し] 理由: GPU粒子計算をフレームに組み込むため — Source/Application/Debug/WindEffectsOverlay.cpp:225
  - Source/Application/Debug/WindEffectsOverlay.cpp:225 `if (Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(*m_hookApp).GetRhiDevice()) {`
  - Source/Application/Debug/WindEffectsOverlay.cpp:234 `Internal::RendererAccess::Get(*m_hookApp).SetFrameComputeHook(RenderEngine::FrameComputeHookSlot::WindEffects, nullptr);`
  - Source/Application/Debug/WindEffectsOverlay.cpp:255 `Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();`
- `BakeErrors` → `RendererAccess` [呼び出し] 理由: デバイスや群衆システム取得の内部窓口を使うため — Source/Application/Debug/RemoteControl/DebugCrowdCommands.cpp:209
  - Source/Application/Debug/RemoteControl/DebugCrowdCommands.cpp:209 `IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();`
  - Source/Application/Debug/RemoteControl/DebugCrowdCommands.cpp:386 `Renderer::Crowd::CrowdSystem& crowd = Internal::RendererAccess::Get(app).GetCrowdSystem();`
  - Source/Application/Debug/RemoteControl/DebugCrowdCommands.cpp:446 `Renderer::RenderEngine& renderer = Internal::RendererAccess::Get(app);`
- `SmokeSurfaceOverlay` → `RendererAccess` [呼び出し] 理由: レンダラー内の資源へ内部窓口で到達するため — Source/Application/Debug/SmokeSurfaceOverlay.cpp:31
  - Source/Application/Debug/SmokeSurfaceOverlay.cpp:31 `extractor = Internal::RendererAccess::Get(app).GetSmokeSurfaceExtractor(&error);`
  - Source/Application/Debug/SmokeSurfaceOverlay.cpp:36 `SmokeVolumeSim& sim = Internal::RendererAccess::Get(app).GetSmokeSimMutable();`
  - Source/Application/Debug/SmokeSurfaceOverlay.cpp:72 `Internal::RendererAccess::Get(app).ClearStaticMeshGpuGeometry(m_attachedIndex);`
- `ParticleCharacterOverlay` → `RendererAccess` [呼び出し] 理由: フレーム内で粒子計算を走らせるため — Source/Application/Debug/ParticleCharacterOverlay.cpp:149
  - Source/Application/Debug/ParticleCharacterOverlay.cpp:149 `Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();`
  - Source/Application/Debug/ParticleCharacterOverlay.cpp:183 `Internal::RendererAccess::Get(app).SetFrameComputeHook(RenderEngine::FrameComputeHookSlot::ParticleCharacter,`
  - Source/Application/Debug/ParticleCharacterOverlay.cpp:209 `if (Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(*m_hookApp).GetRhiDevice()) {`
- `VoxelOccupancyViewer` → `RendererAccess` [呼び出し] 理由: ボクセル化を実行するため — Source/Application/Debug/VoxelOccupancyViewer.cpp:38
  - Source/Application/Debug/VoxelOccupancyViewer.cpp:38 `const Renderer::Voxel::SceneVoxelization& vox = Internal::RendererAccess::GetSceneVoxelization(app);`
  - Source/Application/Debug/VoxelOccupancyViewer.cpp:72 `IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();`
  - Source/Application/Debug/VoxelOccupancyViewer.cpp:78 `if (!Internal::RendererAccess::GetSceneVoxelization(app).Run(*device,`
- `VoxelWindFluidLink` → `RendererAccess` [呼び出し] 理由: レンダラーへ風場をセット・解除するため — Source/Application/Debug/VoxelWindFluidLink.cpp:37
  - Source/Application/Debug/VoxelWindFluidLink.cpp:37 `Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();`
  - Source/Application/Debug/VoxelWindFluidLink.cpp:43 `Internal::RendererAccess::Get(app).ClearVoxelWindField();`
  - Source/Application/Debug/VoxelWindFluidLink.cpp:68 `Internal::RendererAccess::Get(app).ClearVoxelWindField();`
- `IsoSurfaceSceneMeshes` → `RendererAccess` [呼び出し] 理由: メッシュ番号を探すため内部窓口を使う — Source/Application/Debug/IsoSurfaceSceneMeshes.cpp:190
  - Source/Application/Debug/IsoSurfaceSceneMeshes.cpp:190 `const size_t submitted = Internal::RendererAccess::Get(app).GetSceneSubmitter().GetMeshes().size();`
  - Source/Application/Debug/IsoSurfaceSceneMeshes.cpp:197 `const std::vector<Renderer::Mesh>& meshes = Internal::RendererAccess::Get(app).GetSceneSubmitter().GetMeshes();`
  - Source/Application/Debug/IsoSurfaceSceneMeshes.cpp:223 `const size_t submitted = Internal::RendererAccess::Get(app).GetSceneSubmitter().GetMeshes().size();`
- `ParticleCharacterSceneMesh` → `RendererAccess` [呼び出し] 理由: GPUジオメトリを差し替えるため — Source/Application/Debug/ParticleCharacterSceneMesh.cpp:160
  - Source/Application/Debug/ParticleCharacterSceneMesh.cpp:160 `RenderEngine& renderer = Internal::RendererAccess::Get(app);`
  - Source/Application/Debug/ParticleCharacterSceneMesh.cpp:183 `const std::vector<Renderer::Mesh>& meshes = Internal::RendererAccess::Get(app).GetSceneSubmitter().GetMeshes();`
  - Source/Application/Debug/ParticleCharacterSceneMesh.cpp:211 `m_gpuAttached = Internal::RendererAccess::Get(app).SetStaticMeshGpuGeometry(m_meshIndex, vertexBuffer, args);`
- `SurfaceCacheCommandState` → `RendererAccess` [呼び出し] 理由: ビルド結果をレンダラーへ設定・取得するため — Source/Application/Debug/RemoteControl/DebugSurfaceCacheCommands.cpp:138
  - Source/Application/Debug/RemoteControl/DebugSurfaceCacheCommands.cpp:138 `Internal::RendererAccess::Get(app).SetSurfaceCacheScene(std::move(state.latest));`
  - Source/Application/Debug/RemoteControl/DebugSurfaceCacheCommands.cpp:141 `return Internal::RendererAccess::Get(app).GetSurfaceCacheScene();`
  - Source/Application/Debug/RemoteControl/DebugSurfaceCacheCommands.cpp:217 `const std::shared_ptr<SurfaceCacheSceneBuild> scene = Internal::RendererAccess::Get(app).GetSurfaceCacheScene();`
- `VoxelStreamOverlay` → `RendererAccess` [呼び出し] 理由: ストリーム対象のメッシュを得るため — Source/Application/Debug/VoxelStreamOverlay.cpp:46
  - Source/Application/Debug/VoxelStreamOverlay.cpp:46 `auto& submitter = Internal::RendererAccess::Get(app).GetSceneSubmitter();`
- `WindFlowOverlay` → `RendererAccess` [呼び出し] 理由: レンダラー内の結果を読むため — Source/Application/Debug/WindFlowOverlay.cpp:92
  - Source/Application/Debug/WindFlowOverlay.cpp:92 `const Renderer::Voxel::SceneVoxelization& vox = Internal::RendererAccess::GetSceneVoxelization(app);`
- `XorShift32` → `RendererAccess` [呼び出し] 理由: GPUステッパ初期化に必要なため — Source/Application/Debug/WindParticleGpuCheck.cpp:66
  - Source/Application/Debug/WindParticleGpuCheck.cpp:66 `Renderer::RHI::IRHIDevice* device = Internal::RendererAccess::Get(app).GetRhiDevice();`
- `EditorSceneEditor` → `RendererAccess` [呼び出し] 理由: 削除前に使用中資源を解放するため — Source/Application/Editor/EditorSceneEditor.cpp:307
  - Source/Application/Editor/EditorSceneEditor.cpp:307 `Internal::RendererAccess::Get(app).WaitForGPU();`
- `BakeErrors` → `RenderEngine` [呼び出し] 理由: 群衆の有効化などを指示するため — Source/Application/Debug/RemoteControl/DebugCrowdCommands.cpp:447
  - Source/Application/Debug/RemoteControl/DebugCrowdCommands.cpp:447 `Renderer::Crowd::CrowdSystem& crowd = renderer.GetCrowdSystem();`
  - Source/Application/Debug/RemoteControl/DebugCrowdCommands.cpp:459 `renderer.SetCrowdEnabled(*count > 0);`
  - Source/Application/Debug/RemoteControl/DebugCrowdCommands.cpp:512 `Renderer::Crowd::CrowdSystem& crowd = renderer.GetCrowdSystem();`
- `IsoSurfaceSceneMeshes` → `RenderEngine` [呼び出し] 理由: 毎フレーム頂点と描画数を送るため — Source/Application/Debug/IsoSurfaceSceneMeshes.cpp:247
  - Source/Application/Debug/IsoSurfaceSceneMeshes.cpp:247 `const std::vector<Renderer::Mesh>& meshes = renderer.GetSceneSubmitter().GetMeshes();`
  - Source/Application/Debug/IsoSurfaceSceneMeshes.cpp:263 `bool ok = renderer.UpdateStaticMeshDynamicVertices(meshIndex, mesh.vertices.data(), mesh.vertices.size(), 0,`
  - Source/Application/Debug/IsoSurfaceSceneMeshes.cpp:269 `ok = ok && renderer.SetStaticMeshDrawIndexCount(meshIndex, drawSlots * 3);`
- `SmokeSurfaceOverlay` → `RenderEngine` [呼び出し] 理由: 抽出頂点をメッシュに結び付けるため — Source/Application/Debug/SmokeSurfaceOverlay.cpp:108
  - Source/Application/Debug/SmokeSurfaceOverlay.cpp:108 `if (m_attachedIndex != SIZE_MAX && renderer.GetSceneSubmitter().GetMeshes().size() != m_attachedCount) {`
  - Source/Application/Debug/SmokeSurfaceOverlay.cpp:121 `&& renderer.SetStaticMeshGpuGeometry(index, m_extractor->VertexBuffer(), m_extractor->ArgsBuffer())) {`
  - Source/Application/Debug/SmokeSurfaceOverlay.cpp:123 `m_attachedCount = renderer.GetSceneSubmitter().GetMeshes().size();`
- `ParticleCharacterSceneMesh` → `RenderEngine` [呼び出し] 理由: フレームごとの粒子位置を反映するため — Source/Application/Debug/ParticleCharacterSceneMesh.cpp:163
  - Source/Application/Debug/ParticleCharacterSceneMesh.cpp:163 `ok = renderer.UpdateStaticMeshDynamicVertices(m_meshIndex, m_mesh.vertices.data(), m_mesh.vertices.size(), 0, dirty);`
  - Source/Application/Debug/ParticleCharacterSceneMesh.cpp:165 `ok = ok && renderer.SetStaticMeshDrawIndexCount(m_meshIndex,`
- `LightmapSceneBuild` → `LightmapAtlasLayout` [所有/コンポーネント] 理由: 直近の結果を保つため — Source/Application/Debug/RemoteControl/DebugLightmapCommands.cpp:39
  - Source/Application/Debug/RemoteControl/DebugLightmapCommands.cpp:39 `LM::LightmapAtlasLayout layout`
- `LightmapSceneBuild` → `LightmapTexelBakeSettings` [所有/コンポーネント] 理由: コマンド引数を保持 — Source/Application/Debug/RemoteControl/DebugLightmapCommands.cpp:38
  - Source/Application/Debug/RemoteControl/DebugLightmapCommands.cpp:38 `LM::LightmapTexelBakeSettings bakeSettings`
- `LightmapSceneBuild` → `LightmapUnwrapSettings` [所有/コンポーネント] 理由: コマンド引数を保持 — Source/Application/Debug/RemoteControl/DebugLightmapCommands.cpp:37
  - Source/Application/Debug/RemoteControl/DebugLightmapCommands.cpp:37 `LM::LightmapUnwrapSettings unwrapSettings`
- `MotionCommandState` → `BvhImportSettings` [所有/コンポーネント] 理由: コマンド引数を保持 — Source/Application/Debug/RemoteControl/DebugAnimCommands.cpp:279
  - Source/Application/Debug/RemoteControl/DebugAnimCommands.cpp:279 `Renderer::Anim::BvhImportSettings importSettings`
- `ParticleCharacterModel` → `SampleEliminationStats` [所有/コンポーネント] 理由: サンプル間引きの報告用 — Source/Application/Debug/ParticleCharacterModel.h:29
  - Source/Application/Debug/ParticleCharacterModel.h:29 `Renderer::ParticleCharacter::SampleEliminationStats elimination`
- `ParticleCharacterModel` → `SurfaceSampleSet` [所有/コンポーネント] 理由: 粒子配置の元データ — Source/Application/Debug/ParticleCharacterModel.h:23
  - Source/Application/Debug/ParticleCharacterModel.h:23 `Renderer::ParticleCharacter::SurfaceSampleSet set`
- `ParticleCharacterOverlay` → `MolecularBodySettings` [所有/コンポーネント] 理由: 調整値を値で持つため — Source/Application/Debug/ParticleCharacterOverlay.h:164
  - Source/Application/Debug/ParticleCharacterOverlay.h:164 `Renderer::ParticleCharacter::MolecularBodySettings m_settings`
- `ParticleCharacterOverlay` → `ParticleCollisionSettings` [所有/コンポーネント] 理由: 衝突パラメータを値で持つため — Source/Application/Debug/ParticleCharacterOverlay.h:228
  - Source/Application/Debug/ParticleCharacterOverlay.h:228 `Renderer::ParticleCharacter::ParticleCollisionSettings m_sdfCollision`
- `ParticleCharacterOverlay` → `ParticleCollisionStats` [所有/コンポーネント] 理由: 直近結果を表示するため — Source/Application/Debug/ParticleCharacterOverlay.h:229
  - Source/Application/Debug/ParticleCharacterOverlay.h:229 `Renderer::ParticleCharacter::ParticleCollisionStats m_lastSdfStats`
- `VoxelOccupancyViewer` → `OccupancyImage` [所有/コンポーネント] 理由: 再生成を避けキャッシュするため — Source/Application/Debug/VoxelOccupancyViewer.h:58
  - Source/Application/Debug/VoxelOccupancyViewer.h:58 `Renderer::Voxel::OccupancyImage m_image`

## 関係する指摘

- [中] エディタ・デバッグツール から Application への依存は、決まりで許可されていない (13 本) — 例: WindEffectsOverlay→RendererAccess / BakeErrors→RendererAccess / SmokeSurfaceOverlay→RendererAccess
- [中] エディタ・デバッグツール から Renderer への依存は、決まりで許可されていない (14 本) — 例: BakeErrors→RenderEngine / IsoSurfaceSceneMeshes→RenderEngine / SmokeSurfaceOverlay→RenderEngine

## やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

## セグメントの決まり

- エディタ・デバッグツール (seg.app-tools): エディタ UI、リモートデバッグコマンド、各種デバッグオーバーレイ。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, RHI・バックエンド, アプリケーションフレームワーク
- Application (seg.application):  依存してよい先 = (未設定)
- Renderer (seg.renderer):  依存してよい先 = (未設定)

## 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 破棄

着手時に完了済みのため破棄。

- エディタ・デバッグツール → Application (13 本、例 WindEffectsOverlay→RendererAccess): 誤検知 (セグメント推定のずれ)。`.claude/review-map.json:193` で `RendererAccess` が `seg.app-framework` に固定済み。`seg.app-tools` は `seg.app-framework` への依存を許可している (`.claude/review-map.json:101`)。コミット 4c0a1c2。
- エディタ・デバッグツール → Renderer (14 本、例 BakeErrors→RenderEngine): 誤検知。`RenderEngine` は `seg.render-runtime` (`.claude/review-map.json:623`)、Lightmap 設定 3 件と `BvhImportSettings` は `seg.render-core` (同 297, 527, 529, 531)、ParticleCharacter の 5 件と `OccupancyImage` は `seg.render-sim` (同 534〜547, 692) に固定済み。どれも `seg.app-tools` の許可先。コミット 4c0a1c2。
- `seg.application` と `seg.renderer` は review-map.json の segments にもう無い。
- `python .claude/scenarios/review-map-segment-pins.py` (2026-12-03) の「残りのセグメント違反」に `seg.app-tools|seg.application` と `seg.app-tools|seg.renderer` は出ない。項目 6 (Renderer / Common に入るクラスが無い) は OK。同じシナリオの項目 2 と 4 は CinemaApp / WaveApp の Sample クラスが heuristic に戻ったことによる NG で、このタスクとは別件。
