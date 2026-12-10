---
title: SSR パスの手動バリアをグラフの宣言に置き換える
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-04
updated: 2026-12-09
source: "20260826-todo183 の作業中に見つけた"
---

## 背景
20260826-todo183 (パスがグラフを迂回してリソースへ触る経路) の作業で、タスクに名前のあった 6 パスは Setup() で宣言済みと
分かった。サービスの `cmdList` の参照キャプチャとエンコーダーの差し替え追従は、コミット 14af845 で入った。
同じ種類の迂回が、6 パス以外にまだ残っている。

`RenderPassGBufferData` / `RenderPassAoData` / `RenderPassSsrData` の生の `ID3D12Resource*` は、今は
`ScreenSpaceReflectionRenderPass.cpp:100-134, 205-222` が使っている。SSR はパスの中で SceneColor をコピーしてから compute で読むので、手動バリアで
状態を往復させ、最後にグラフが覚えている状態へ戻している。グラフの宣言と合っているうちは壊れない。ただし宣言を変えると、
before-state の食い違い (id=527 など) が出やすい。

## 範囲 (2026-12-05 に SSR だけへ絞った)
- 手動バリアがあるのは SSR 本体 (`ScreenSpaceReflectionRenderPass.cpp` の 100-134 行と 205-222 行) だけ。
- `SSAORenderPass`、`SSAOTemporalRenderPass`、`ScreenSpaceReflectionCompositeRenderPass` に手動バリアは無い (確認済み)。SSAO は完了条件から外した。
- 20261202-ssr-hiz-trace との境界: バリアはこのタスク、トレースはあちら。

## やること
- SSR をコピーのパスと compute のパスに分ける (コピーは ReadAsCopySource / WriteAsCopyDest で宣言する) など、
  手動バリアをグラフの宣言に置き換える案を出す。

## 完了条件
- SSR パスに手動の ResourceBarrier が残らない (残すならその理由をコメントに書く)。
- PBRApp Debug でデバッグレイヤーに新しい id が出ない (`ssr-roughness-blur.py`、`pso-rhi-ssao.py`)。

## 統合
2026-12-09 に `20261209-merge-ssr-rest.md` の段 3 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
