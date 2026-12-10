---
title: [レビュー] レンダラーランタイム から Renderer への依存は、決まりで許可されていない (3 本)
status: done
agent: claude
model: claude-opus-5-5
auto: true
priority: 2
created: 2026-12-01
updated: 2026-12-04
source: Work Hub レビュー地図 (2026-12-01T20:09:55+09:00)
review_nodes: cpp:SasamiEngine::Renderer::Runtime::FrameRenderContext, cpp:SasamiEngine::Renderer::Runtime::FrameRenderContext::ShadowRecordStats, cpp:SasamiEngine::Renderer::SWRTExecutor::PartialBehavior, cpp:SasamiEngine::Renderer::Frame::RendererFrameCoordinator::FrameContext
review_finding: f.segv.seg.render-runtime|seg.renderer
---

## 背景

レンダラーランタイム から Renderer への依存は、決まりで許可されていない (3 本)

例: FrameRenderContext→ShadowRecordStats / FrameRenderContext→PartialBehavior / FrameRenderContext→FrameContext

(指摘の種類: segment_violation、重さ: 中)

## 対象のクラス

- `FrameRenderContext` (セグメント: レンダラーランタイム / 役割: 1フレームの描画実行コンテキスト) — Source/Renderer/Runtime/FrameRenderContext.h:45
- `ShadowRecordStats` (セグメント: Renderer / 役割: シャドウ記録の統計) — Source/Renderer/Runtime/FrameRenderContext.h:62
- `PartialBehavior` (セグメント: Renderer / 役割: 性能プリセット由来の品質設定) — Source/Renderer/RayTracing/SWRTExecutor.h:27
- `FrameContext` (セグメント: Renderer / 役割: フレーム別GPU資源の束) — Source/Renderer/Frame/RendererFrameCoordinator.h:15

## 対象の関係

- `FrameRenderContext` → `ShadowRecordStats` [所有/コンポーネント] 理由: フレーム内の集計をまとめる — Source/Renderer/Runtime/FrameRenderContext.h:68
  - Source/Renderer/Runtime/FrameRenderContext.h:68 `ShadowRecordStats shadowRecordStats`
- `FrameRenderContext` → `PartialBehavior` [所有/コンポーネント] 理由: SWRTの挙動をフレーム単位で固定する — Source/Renderer/Runtime/FrameRenderContext.h:72
  - Source/Renderer/Runtime/FrameRenderContext.h:72 `SWRTExecutor::PartialBehavior partialBehavior`
- `FrameRenderContext` → `FrameContext` [参照 (弱/アセット)] 理由: コーディネータ所有の資源を借用する — Source/Renderer/Runtime/FrameRenderContext.h:49
  - Source/Renderer/Runtime/FrameRenderContext.h:49 `RendererFrameCoordinator::FrameContext frame`

## 関係する指摘

- [中] レンダラーランタイム から Renderer への依存は、決まりで許可されていない (3 本) — 例: FrameRenderContext→ShadowRecordStats / FrameRenderContext→PartialBehavior / FrameRenderContext→FrameContext

## やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

## セグメントの決まり

- レンダラーランタイム (seg.render-runtime): Renderer 本体、フレーム調整、コマンド提出、出力ターゲット、準備状態、スクリーンショットなどフレーム全体の統括。 依存してよい先 = 基盤ユーティリティ, RHI・バックエンド, レンダラー中核リソース・シーン, GPU/CPU シミュレーション・ボクセル, RenderGraph とレンダーパス
- Renderer (seg.renderer):  依存してよい先 = (未設定)

## 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 結果

ソースは変えていない。3 本とも、Work Hub が heuristic で付けた「Renderer」セグメント (review-map.json の segments に無い) に先のクラスが入っていたための誤検知だった。今の review-map.json の pins で、先のクラスはすでに決まったセグメントに入っている。

- `ShadowRecordStats`: seg.render-runtime (`.claude/review-map.json` の `Runtime::FrameRenderContext::ShadowRecordStats` の pin)。元の `FrameRenderContext` と同じセグメントになる。
- `PartialBehavior`: seg.render-core (`SWRTExecutor::PartialBehavior` の pin)。render-runtime から render-core は許可されている。
- `RendererFrameCoordinator::FrameContext`: seg.render-runtime (`Frame::RendererFrameCoordinator::FrameContext` の pin)。同じセグメント内。

ただし 2026-12-03 22:38 に出し直された graph.json でも、同じ指摘 id `f.segv.seg.render-runtime|seg.renderer` が別の 2 本 (RenderEngine → MotionVectorRenderPass) で出ていた。新しく足された次のクラスに pin が無く、heuristic の seg.renderer に残っていたためで、`.claude/review-map.json` に pin を足した。

- `MotionVectorRenderPass` → seg.render-graph (`.claude/review-map.json:534`。クラスは `Source/Renderer/Passes/PostProcess/MotionVectorRenderPass.h:20` で、IRenderPass 実装)
- `RenderEngine::TemporalUpscaleState` → seg.render-runtime (`.claude/review-map.json:626`。型は `Source/Renderer/Runtime/Renderer.h:347` で、RenderEngine の入れ子型)

同じ graph で heuristic のまま残っていた CinemaApp / WaveApp の新しいクラス (CinemaCameraPath、CinemaSkyController、CinemaSkyController::LoopClock、CinemaSurfFoam、WaveFlipTank、WaveWind) も、ほかのサンプルのクラスに合わせて seg.samples に pin した (`.claude/review-map.json:732`、`:737`〜`:739`、`:829`〜`:830`)。これが無いとシナリオの項目 2 と 4 が NG になり、`f.segv.seg.samples|seg.sample-cinemaapp` などの指摘も出ていた。

`.claude/scenarios/review-map-segment-pins.py` に項目 7 (`review-map-segment-pins.py:92`〜`:102`) を足した。このタスクの 3 本 (own 2 本と ref 1 本) を、線の種類と接続先の組で選ぶ。3 本がどれもグラフにあり、同じセグメント内か許可された組なら OK になる。include の線は違反の判定に使われないので、数えない。流した結果は項目 1〜7 がすべて OK、終了コード 0。残りのセグメント違反は `f.segv.seg.render-graph|seg.render-runtime` と `f.segv.seg.render-sim|seg.app-framework` の 2 件で、どちらも既存タスク (20261201-autoexposure.md ほか) が扱う。

## 動作確認

- `PYTHONIOENCODING=utf-8 python .claude/scenarios/review-map-segment-pins.py` を流す。項目 1〜7 が OK、`PASS`、終了コード 0。「残りのセグメント違反」に seg.renderer を含む id が無いこと。
- Work Hub のレビュー地図で「構造を読む」をやり直し、`f.segv.seg.render-runtime|seg.renderer` の指摘が出ないこと (保存済みの graph.json は出し直すまで変わらないので、シナリオでは確かめられない)。
- ビルド: ソースは変えていないので不要。

## 動作確認の結果

2026-12-04 確認。結果は NG のため todo に戻す (コードと review-map.json は変えていない)。

- `PYTHONIOENCODING=utf-8 python .claude/scenarios/review-map-segment-pins.py` → 終了コード 1、`FAIL`。
  - OK: 項目 1、3、5、7。このタスクの 3 本 (FrameRenderContext → ShadowRecordStats / PartialBehavior / FrameContext) は許可された組になっている。
  - NG 2: `InputSystem` → `TapGesture` の線 (seg.app-framework → seg.application)。
  - NG 4: heuristic のまま残るクラスがある。`Source/Application/Input/TapGesture.h`、`Source/Renderer/Passes/PostProcess/TemporalUpscaler.h`、`FsrTemporalUpscaler.cpp`。
  - NG 6: `f.segv.seg.render-runtime|seg.renderer` と `f.segv.seg.renderer|seg.rhi` が残る。seg.renderer に `TemporalUpscaler`、`TemporalUpscalerDispatch`、`ITemporalUpscalerBackend`、`FsrTemporalUpscalerBackend` が入っている。
  - 残りのセグメント違反に seg.renderer を含む id が 2 件ある (手順の期待は 0 件)。
- 原因: graph.json は 2026-12-04 01:29 に出し直されていた。pin を足したコミット (371cb26、00:38) の後に入った、または前の graph に無かったクラスに pin が無い。
  - `f.segv.seg.render-runtime|seg.renderer` の今の線は `RenderEngine|create|TemporalUpscaler` の 1 本だけ (元の 3 本ではない)。
  - `f.segv.seg.renderer|seg.rhi`: `TemporalUpscaler` → `RHI::Resource` (own / call)。
  - `f.segv.seg.app-framework|seg.application`: `InputSystem` → `TapGesture` (own / call)。TapGesture は 32e4441 (01:00) で追加。
- 直すこと (実装のセッション): `.claude/review-map.json` の pins に TemporalUpscaler 系 4 クラス (TemporalUpscaler.h / FsrTemporalUpscaler.cpp のクラス) と `Application::Input::TapGesture` / `TapGesture::State` を足す。置き先は既存の同種クラスに合わせる (例: PostProcess のパスと同じ seg.render-graph、WindTapGesture と同じ seg.app-framework)。足したあとシナリオが項目 1〜7 すべて OK になることを確かめる。
- Work Hub の「構造を読む」のやり直しは、シナリオが通ってからユーザーに確かめてもらう。

## 動作確認の結果への対応 (2026-12-04)

`.claude/review-map.json` の pins に 6 件を足した (ほかの行は変えていない)。

- `FsrTemporalUpscalerBackend` (FsrTemporalUpscaler.cpp の無名名前空間、id は `cpp:Renderer/...@Source/...` の形) → seg.render-graph (`.claude/review-map.json:136`)
- `ITemporalUpscalerBackend` → seg.render-graph (`:525`)、`TemporalUpscaler` / `TemporalUpscalerDispatch` → seg.render-graph (`:539`〜`:540`)。Passes/PostProcess にあり、include は Common と RHI だけ (`Source/Renderer/Passes/PostProcess/TemporalUpscaler.h:3`〜`:4`) なので、MotionVectorRenderPass と同じ置き先にした。RenderEngine → TemporalUpscaler (render-runtime → render-graph) と TemporalUpscaler → RHI::Resource (render-graph → rhi) はどちらも許可された組になる。
- `Application::Input::TapGesture` / `TapGesture::State` → seg.app-framework (`:192`〜`:193`)。WindTapGesture と同じ。

シナリオを流した結果は項目 1〜7 がすべて OK、`PASS`、終了コード 0。残りのセグメント違反は `f.segv.seg.render-graph|seg.render-runtime` と `f.segv.seg.render-sim|seg.app-framework` の 2 件で、seg.renderer を含む id は無い。

## 動作確認の結果 (2 回目、2026-12-04)

結果は OK のため done にする。

- `PYTHONIOENCODING=utf-8 python .claude/scenarios/review-map-segment-pins.py` → 終了コード 0、`PASS` (0.4 秒)。項目 1〜7 がすべて OK。残りのセグメント違反は `f.segv.seg.render-graph|seg.render-runtime` と `f.segv.seg.render-sim|seg.app-framework` の 2 件で、seg.renderer を含む id は無い。
- `.claude/review-map.json` に前回の指摘の 6 件 (`:136`、`:192`〜`:193`、`:525`、`:539`〜`:540`) が入っていることを確かめた。
- 保存済み graph.json は 2026-12-04 01:29 のままで出し直されていないので、今のソースからグラフを組み直す `.claude/scenarios/review-map-rebuilt-edges.py` に項目 8 (`f.segv.seg.render-runtime|seg.renderer` が無いこと) を足して流した。2 回とも項目 0〜8 が OK、`PASS`、終了コード 0。
- 組み直したグラフでは、bedb002 (花火) で入った `FireworkSystem` 系 5 クラスと `FireworkSpriteRenderPass` に pin が無く heuristic の seg.renderer に残る。そのため `f.segv.seg.app-framework|seg.renderer` (ApplicationCore → FireworkSystem) と `f.segv.seg.renderer|seg.render-core` (FireworkSpriteRenderPass → DynamicVertexRing) が出る。このタスクの id とは別の組なので、`20261204-review-map-firework-pins.md` に起票した。
- ビルド: ソースは変えていないので流していない。

ユーザーに確かめてほしいこと: Work Hub のレビュー地図で「構造を読む」をやり直し、`f.segv.seg.render-runtime|seg.renderer` が出ないこと (花火の pin を足す前なら、上の 2 件の seg.renderer の指摘は出る)。
