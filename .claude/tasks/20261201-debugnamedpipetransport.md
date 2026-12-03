---
title: [レビュー] アプリケーションフレームワーク から エディタ・デバッグツール への依存は、決まりで許可されていない (16 本)
status: done
agent: claude
model: claude-opus-5-5
auto: true
priority: 2
created: 2026-12-01
updated: 2026-12-03
source: Work Hub レビュー地図 (2026-12-01T20:09:55+09:00)
review_nodes: cpp:SasamiEngine::Application::Runtime::ApplicationCore, cpp:SasamiEngine::Application::Debug::DebugRemoteControlServer, cpp:SasamiEngine::Application::Editor::EditorModeController, cpp:SasamiEngine::Application::Debug::DebugNamedPipeTransport, cpp:SasamiEngine::Application::Editor::EditorStartupSettings, cpp:SasamiEngine::Application::Debug::FrameRecorder, cpp:SasamiEngine::Application::Debug::ParticleCharacterOverlay, cpp:SasamiEngine::Application::Debug::SmokeSurfaceOverlay, cpp:SasamiEngine::Application::Debug::VoxelOccupancyViewer, cpp:SasamiEngine::Application::Debug::VoxelStreamOverlay, cpp:SasamiEngine::Application::Debug::VoxelWindFluidLink, cpp:SasamiEngine::Application::Debug::WindEffectsOverlay, cpp:SasamiEngine::Application::Debug::WindFlowOverlay, cpp:SasamiEngine::Application::Editor::DirectionalLightGizmo, cpp:SasamiEngine::Application::Editor::EditorWindows
review_finding: f.segv.seg.app-framework|seg.app-tools
---

## 背景

アプリケーションフレームワーク から エディタ・デバッグツール への依存は、決まりで許可されていない (16 本)

例: ApplicationCore→DebugRemoteControlServer / ApplicationCore→EditorModeController / ApplicationCore→DebugNamedPipeTransport

(指摘の種類: segment_violation、重さ: 中)

## 対象のクラス

- `ApplicationCore` (セグメント: アプリケーションフレームワーク / 役割: アプリ全体を統括する中核クラス) — Source/Application/ApplicationCore.h:80
- `DebugRemoteControlServer` (セグメント: エディタ・デバッグツール / 役割: リモート制御の最上位ファサード) — Source/Application/Debug/RemoteControl/DebugRemoteControlServer.h:15
- `EditorModeController` (セグメント: エディタ・デバッグツール / 役割: EditorMode の毎フレーム判定) — Source/Application/Editor/EditorModeController.h:18
- `DebugNamedPipeTransport` (セグメント: エディタ・デバッグツール / 役割: 名前付きパイプによるデバッグ通信) — Source/Application/Debug/RemoteControl/DebugNamedPipeTransport.h:15
- `EditorStartupSettings` (セグメント: エディタ・デバッグツール / 役割: imgui.ini の起動状態エントリ) — Source/Application/Editor/EditorStartupSettings.h:11
- `FrameRecorder` (セグメント: エディタ・デバッグツール / 役割: 毎フレームのバックバッファ録画) — Source/Application/Debug/FrameRecorder.h:28
- `ParticleCharacterOverlay` (セグメント: エディタ・デバッグツール / 役割: 粒子キャラクターのデバッグ表示と操作) — Source/Application/Debug/ParticleCharacterOverlay.h:67
- `SmokeSurfaceOverlay` (セグメント: エディタ・デバッグツール / 役割: GPU煙シムのライブ等値面表示) — Source/Application/Debug/SmokeSurfaceOverlay.h:29
- `VoxelOccupancyViewer` (セグメント: エディタ・デバッグツール / 役割: ボクセル占有の ImGui ビューア) — Source/Application/Debug/VoxelOccupancyViewer.h:26
- `VoxelStreamOverlay` (セグメント: エディタ・デバッグツール / 役割: ボクセルチャンクストリーム管理オーバーレイ) — Source/Application/Debug/VoxelStreamOverlay.h:19
- `VoxelWindFluidLink` (セグメント: エディタ・デバッグツール / 役割: 投影風を流体シムへ渡す橋渡し) — Source/Application/Debug/VoxelWindFluidLink.h:22
- `WindEffectsOverlay` (セグメント: エディタ・デバッグツール / 役割: 風による煙・炎・花びらの効果統括) — Source/Application/Debug/WindEffectsOverlay.h:74
- `WindFlowOverlay` (セグメント: エディタ・デバッグツール / 役割: 風トレーサー粒子の表示と風場構築) — Source/Application/Debug/WindFlowOverlay.h:66
- `DirectionalLightGizmo` (セグメント: エディタ・デバッグツール / 役割: 平行光源の太陽マーカー描画) — Source/Application/Editor/DirectionalLightGizmo.h:15
- `EditorWindows` (セグメント: エディタ・デバッグツール / 役割: エディタ全パネルの所有・統括) — Source/Application/Editor/EditorWindows.h:43

## 対象の関係

- `ApplicationCore` → `DebugRemoteControlServer` [呼び出し] 理由: リモート操作用コマンドをコアから登録するため — Source/Application/ApplicationCore.cpp:181
  - Source/Application/ApplicationCore.cpp:181 `Debug::RegisterSceneCommands(server->Registry(), *this);`
  - Source/Application/ApplicationCore.cpp:182 `Debug::RegisterCaptureCommands(server->Registry(), *this);`
  - Source/Application/ApplicationCore.cpp:183 `Debug::RegisterRenderCommands(server->Registry(), *this);`
- `ApplicationCore` → `EditorModeController` [呼び出し] 理由: モード遷移の処理を専用クラスに委譲するため — Source/Application/ApplicationCore.cpp:1064
  - Source/Application/ApplicationCore.cpp:1064 `m_editorModeController.Tick(*this);`
  - Source/Application/ApplicationCore.h:157 `EditorMode GetEditorMode() const { return m_editorModeController.Mode(); }`
- `ApplicationCore` → `DebugNamedPipeTransport` [生成] 理由: 名前付きパイプ経由のリモート制御を有効にするため — Source/Application/ApplicationCore.cpp:205
  - Source/Application/ApplicationCore.cpp:205 `? std::make_unique<Debug::DebugNamedPipeTransport>(std::string(R"(\\.\pipe\)") + pipeName)`
  - Source/Application/ApplicationCore.cpp:206 `: std::make_unique<Debug::DebugNamedPipeTransport>();`
- `ApplicationCore` → `EditorStartupSettings` [呼び出し] 理由: 起動時にエディタ設定をウィンドウ群へ登録するため — Source/Application/ApplicationCore.cpp:537
  - Source/Application/ApplicationCore.cpp:537 `EditorStartupSettings::Register(*m_editorWindows);`
- `ApplicationCore` → `DebugRemoteControlServer` [生成] — Source/Application/ApplicationCore.cpp:180
  - Source/Application/ApplicationCore.cpp:180 `auto server = std::make_unique<Debug::DebugRemoteControlServer>();`
- `ApplicationCore` → `FrameRecorder` [生成] — Source/Application/ApplicationCore.cpp:150
  - Source/Application/ApplicationCore.cpp:150 `m_frameRecorder = std::make_unique<Debug::FrameRecorder>();`
- `ApplicationCore` → `ParticleCharacterOverlay` [生成] — Source/Application/ApplicationCore.cpp:152
  - Source/Application/ApplicationCore.cpp:152 `m_particleCharacterOverlay = std::make_unique<Debug::ParticleCharacterOverlay>();`
- `ApplicationCore` → `SmokeSurfaceOverlay` [生成] — Source/Application/ApplicationCore.cpp:153
  - Source/Application/ApplicationCore.cpp:153 `m_smokeSurfaceOverlay = std::make_unique<Debug::SmokeSurfaceOverlay>();`
- `ApplicationCore` → `VoxelOccupancyViewer` [生成] — Source/Application/ApplicationCore.cpp:147
  - Source/Application/ApplicationCore.cpp:147 `m_voxelViewer = std::make_unique<Debug::VoxelOccupancyViewer>();`
- `ApplicationCore` → `VoxelStreamOverlay` [生成] — Source/Application/ApplicationCore.cpp:151
  - Source/Application/ApplicationCore.cpp:151 `m_voxelStreamOverlay = std::make_unique<Debug::VoxelStreamOverlay>();`
- `ApplicationCore` → `VoxelWindFluidLink` [生成] — Source/Application/ApplicationCore.cpp:154
  - Source/Application/ApplicationCore.cpp:154 `m_voxelWindFluidLink = std::make_unique<Debug::VoxelWindFluidLink>();`
- `ApplicationCore` → `WindEffectsOverlay` [生成] — Source/Application/ApplicationCore.cpp:149
  - Source/Application/ApplicationCore.cpp:149 `m_windEffectsOverlay = std::make_unique<Debug::WindEffectsOverlay>();`
- `ApplicationCore` → `WindFlowOverlay` [生成] — Source/Application/ApplicationCore.cpp:148
  - Source/Application/ApplicationCore.cpp:148 `m_windFlowOverlay = std::make_unique<Debug::WindFlowOverlay>();`
- `ApplicationCore` → `DirectionalLightGizmo` [生成] — Source/Application/ApplicationCore.cpp:155
  - Source/Application/ApplicationCore.cpp:155 `m_directionalLightGizmo = std::make_unique<DirectionalLightGizmo>();`
- `ApplicationCore` → `EditorWindows` [生成] — Source/Application/ApplicationCore.cpp:156
  - Source/Application/ApplicationCore.cpp:156 `m_editorWindows = std::make_unique<EditorWindows>();`
- `ApplicationCore` → `EditorModeController` [所有/コンポーネント] — Source/Application/ApplicationCore.h:584
  - Source/Application/ApplicationCore.h:584 `EditorModeController m_editorModeController`

## 関係する指摘

- [中] アプリケーションフレームワーク から エディタ・デバッグツール への依存は、決まりで許可されていない (16 本) — 例: ApplicationCore→DebugRemoteControlServer / ApplicationCore→EditorModeController / ApplicationCore→DebugNamedPipeTransport

## やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

## セグメントの決まり

- アプリケーションフレームワーク (seg.app-framework): ApplicationCore、起動、オブジェクト/コンポーネント/ECS、ローダ、入力、UI 基盤、ビューポート、ゲームプレイ部品。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, RHI・バックエンド
- エディタ・デバッグツール (seg.app-tools): エディタ UI、リモートデバッグコマンド、各種デバッグオーバーレイ。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, RHI・バックエンド, アプリケーションフレームワーク

## 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 破棄

着手時に完了済みのため破棄

- 関係の変更: タスク `20261201-startupcoordinator.md` (status done、2026-12-02 動作確認済み) で、ApplicationCore が持っていたオーバーレイ・ギズモ・エディタウィンドウ・EditorModeController・DebugRemoteControlServer (パイプ生成とコマンド登録を含む) の生成と所有を `Tools::AppTools` (`Source/Application/Tools/AppTools.h:18`) へ移した。ApplicationCore は framework 側の `IAppTools` (`Source/Application/IAppTools.h:11`) だけを `m_tools` (`Source/Application/ApplicationCore.h:544`) で持ち、AppTools を入れるのは `RunApplication` (`Source/Application/ApplicationEntryPoint.h:103`)。対象の 14 クラス名は ApplicationCore*.cpp / ApplicationCore.h のコメント以外に 0 件 (grep で確認)。
- ビルド: 上のタスクの動作確認で `app-tools-split.py --build --launch` (Release)・`--build --config Debug`・9 アプリの Release ビルドがすべて PASS (2026-12-02)。今回 `python -I .claude/scenarios/app-tools-split.py` (ソース検査 14 項目) を流し、全 OK・終了コード 0。
- 地図の線: 2026-12-03T13:04:45 にスキャンした Work Hub の graph.json で、ApplicationCore から出る 121 本の線のうち app-tools 行きは 0 本、findings にも `seg.app-framework|seg.app-tools` は無い。`review-map-segment-pins.py` の「残りのセグメント違反」にもこの組は出ない (このシナリオ自体は別件の項目 2・4 で FAIL)。
- 注意: この変更は作業ツリーにあり未コミット (`Source/AppFramework` → `Source/Application` の大きな未コミット変更の一部)。コミットは別作業。

