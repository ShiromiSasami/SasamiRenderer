---
title: [レビュー] 依存違反: アプリケーションフレームワーク から出る依存 (2 件)
status: done
agent: claude
model: claude-opus-5-5
auto: true
priority: 2
created: 2026-12-02
updated: 2026-12-03
source: Work Hub レビュー地図 (2026-12-02T00:51:18+09:00)
review_nodes: cpp:SasamiEngine::Application::Boot::StartupCoordinator, cpp:SasamiEngine::Application::CpuTexturePathCache, cpp:SasamiEngine::Application::Input::InputSystem, cpp:SasamiEngine::Application::Piece, cpp:SasamiEngine::Application::UI::UIRenderBackendDx12, cpp:SasamiEngine::Application::Viewport::ViewportPresenter, cpp:SasamiEngine::Application::Runtime::ApplicationCore, cpp:SasamiEngine::Application::Internal::RendererAccess, cpp:SasamiEngine::Application::CpuTexturePathCache::Slot, cpp:SasamiEngine::Application::Input::InputSystem::GamepadState, cpp:SasamiEngine::Application::UI::UIRenderBackendDx12::ExternalTexture, cpp:SasamiEngine::Renderer::Runtime::RenderEngine, cpp:SasamiEngine::Renderer::Scene::CpuTextureRgba8
review_findings: f.segv.seg.app-framework|seg.application, f.segv.seg.app-framework|seg.renderer
---

## 背景

同じセグメントから出る依存違反を束ねた。元側のコードを 1 回読んで、まとめて直す。

関係する指摘の 1 件ごとに、結果 (直した / 誤検知 / 見送り) と理由を本文に書く。

## 対象のクラス

- `StartupCoordinator` (セグメント: アプリケーションフレームワーク / 役割: 起動フェーズを進めるブートステートマシン) — Source/Application/Boot/StartupCoordinator.h:27
- `CpuTexturePathCache` (セグメント: アプリケーションフレームワーク / 役割: CPUテクスチャのパス単位キャッシュ) — Source/Application/Component/CpuTexturePathCache.h:18
- `InputSystem` (セグメント: アプリケーションフレームワーク / 役割: 入力の集約とイベント配信) — Source/Application/Input/InputSystem.h:19
- `Piece` (セグメント: アプリケーションフレームワーク / 役割: 静的モデル分割時のメッシュ断片) — Source/Application/Object/StaticModelSlicer.cpp:35
- `UIRenderBackendDx12` (セグメント: アプリケーションフレームワーク / 役割: ImGuiのD3D12バックエンド) — Source/Application/UI/Backend/UIRenderBackendDx12.h:17
- `ViewportPresenter` (セグメント: アプリケーションフレームワーク / 役割: エディタ表示時のビュー提示を制御) — Source/Application/Viewport/ViewportPresenter.h:21
- `ApplicationCore` (セグメント: アプリケーションフレームワーク / 役割: アプリ全体を統括する中核クラス) — Source/Application/ApplicationCore.h:77
- `RendererAccess` (セグメント: Application / 役割: アプリからレンダラー内部への内部アクセサ) — Source/Application/Internal/RendererAccess.h:11
- `Slot` (セグメント: Application / 役割: テクスチャパスキャッシュの1エントリ枠) — Source/Application/Component/CpuTexturePathCache.cpp:28
- `GamepadState` (セグメント: Application / 役割: ゲームパッド状態) — Source/Application/Input/InputSystem.h:23
- `ExternalTexture` (セグメント: Application / 役割: DX12外部テクスチャのデスクリプタ対) — Source/Application/UI/Backend/UIRenderBackendDx12.h:49
- `RenderEngine` (セグメント: Renderer / 役割: レンダラー本体の統括) — Source/Renderer/Runtime/Renderer.h:139
- `CpuTextureRgba8` (セグメント: Renderer / 役割: CPU側テクスチャデータ) — Source/Renderer/Scene/RenderProxy.h:25

## 対象の関係

- `StartupCoordinator` → `RendererAccess` [呼び出し] 理由: 内部アクセサ経由でレンダラーの準備状態を参照するため — Source/Application/Boot/StartupCoordinator.cpp:136
  - Source/Application/Boot/StartupCoordinator.cpp:136 `const RendererReadyState& readyState = Internal::RendererAccess::Get(m_app).GetReadyState();`
- `CpuTexturePathCache` → `Slot` [生成] 理由: パスごとの排他ロード単位のため — Source/Application/Component/CpuTexturePathCache.cpp:50
  - Source/Application/Component/CpuTexturePathCache.cpp:50 `entry = std::make_shared<Slot>();`
- `InputSystem` → `GamepadState` [所有/コンポーネント] 理由: 入力システム内部の状態のため — Source/Application/Input/InputSystem.h:78
  - Source/Application/Input/InputSystem.h:78 `GamepadState m_gamepads`
- `Piece` → `RendererAccess` [呼び出し] 理由: リソース差替え前にGPU使用の終了を保証するため — Source/Application/Object/StaticModelSlicer.cpp:373
  - Source/Application/Object/StaticModelSlicer.cpp:373 `Internal::RendererAccess::Get(app).WaitForGPU();`
- `UIRenderBackendDx12` → `ExternalTexture` [所有/コンポーネント] 理由: ビュー表示用の状態を持つため — Source/Application/UI/Backend/UIRenderBackendDx12.h:57
  - Source/Application/UI/Backend/UIRenderBackendDx12.h:57 `ExternalTexture m_external`
- `ViewportPresenter` → `RendererAccess` [呼び出し] 理由: 準備済みならアプリ内部経由でレンダラーを得るため — Source/Application/Viewport/ViewportPresenter.cpp:19
  - Source/Application/Viewport/ViewportPresenter.cpp:19 `RenderEngine* renderer = app.IsRendererReady() ? &Internal::RendererAccess::Get(app) : nullptr;`
- `ViewportPresenter` → `RenderEngine` [呼び出し] 理由: 対応状況を見てビュー出力をオン/オフするため — Source/Application/Viewport/ViewportPresenter.cpp:28
  - Source/Application/Viewport/ViewportPresenter.cpp:28 `const bool want = renderer != nullptr && renderer->SupportsViewOutput() && renderer->SupportsD3D12OverlayRendering()`
  - Source/Application/Viewport/ViewportPresenter.cpp:28 `const bool want = renderer != nullptr && renderer->SupportsViewOutput() && renderer->SupportsD3D12OverlayRendering()`
  - Source/Application/Viewport/ViewportPresenter.cpp:36 `renderer->SetViewOutput(false);`
- `ApplicationCore` → `RenderEngine` [呼び出し] 理由: シーン状態をレンダラーへ渡して描画させるため — Source/Application/ApplicationObjectManagement.cpp:249
  - Source/Application/ApplicationObjectManagement.cpp:249 `renderer.ClearRenderObjects();`
  - Source/Application/ApplicationObjectManagement.cpp:268 `renderer.SubmitRenderProxies(std::move(proxies));`
  - Source/Application/ApplicationObjectManagement.cpp:292 `renderer.SubmitSkinnedRenderProxies(std::move(proxies));`
- `ApplicationCore` → `RenderEngine` [生成] 理由: コアが描画エンジンの生成と寿命を管理するため — Source/Application/ApplicationCore.cpp:449
  - Source/Application/ApplicationCore.cpp:449 `m_renderer = std::make_unique<RenderEngine>();`
  - Source/Application/ApplicationCore.cpp:491 `m_renderer = std::make_unique<RenderEngine>();`
- `CpuTexturePathCache` → `CpuTextureRgba8` [生成] 理由: デコード結果を共有保持するため — Source/Application/Component/CpuTexturePathCache.cpp:77
  - Source/Application/Component/CpuTexturePathCache.cpp:77 `auto textureData = std::make_shared<CpuTextureRgba8>();`

## 関係する指摘

- [中] アプリケーションフレームワーク から Application への依存は、決まりで許可されていない (6 本) — 例: StartupCoordinator→RendererAccess / CpuTexturePathCache→Slot / InputSystem→GamepadState
- [中] アプリケーションフレームワーク から Renderer への依存は、決まりで許可されていない (4 本) — 例: ViewportPresenter→RenderEngine / ApplicationCore→RenderEngine / ApplicationCore→RenderEngine

## やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

## セグメントの決まり

- アプリケーションフレームワーク (seg.app-framework): ApplicationCore、起動、オブジェクト/コンポーネント/ECS、ローダ、入力、UI 基盤、ビューポート、ゲームプレイ部品。 依存してよい先 = 基盤ユーティリティ, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス, レンダラーランタイム, RHI・バックエンド
- Application (seg.application):  依存してよい先 = (未設定)
- Renderer (seg.renderer):  依存してよい先 = (未設定)

## 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 破棄

着手時に完了済みのため破棄。

- f.segv.seg.app-framework|seg.application (6 本): 誤検知。先の RendererAccess / Slot / GamepadState / ExternalTexture は Application セグメントではなく app-framework に pin 済み (.claude/review-map.json:144, :190, :193, :236、コミット 4c0a1c2)。同じセグメント内の依存になる。
- f.segv.seg.app-framework|seg.renderer (4 本): 誤検知。RenderEngine は seg.render-runtime (.claude/review-map.json:623)、CpuTextureRgba8 は seg.render-core (.claude/review-map.json:635) に pin 済みで、どちらも app-framework の「依存してよい先」に入っている。コードの変更は要らない。
- 確認: `python .claude/scenarios/review-map-segment-pins.py` が終了コード 0 (2026-12-03)。2 で Source/Application/ から出る 3289 本の依存線がすべて許可された組になり、6 で Renderer セグメントの違反とクラスが 0 件。残りのセグメント違反は `seg.render-graph|seg.render-runtime` と `seg.render-sim|seg.app-framework` だけで、このタスクの 2 件は含まれない。
