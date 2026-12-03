---
title: SSR / SSAO パスの手動バリアをグラフの宣言に置き換える
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-04
updated: 2026-12-04
source: "20260826-todo183 の作業中に見つけた"
---

## 背景
20260826-todo183 (パスがグラフを迂回してリソースへ触る経路) の作業で、タスクに名前のあった 6 パスは Setup() で宣言済みと
分かった。サービスの `cmdList` の参照キャプチャとエンコーダーの差し替え追従は、コミット 14af845 で入った。
同じ種類の迂回が、6 パス以外にまだ残っている。

`RenderPassGBufferData` / `RenderPassAoData` / `RenderPassSsrData` の生の `ID3D12Resource*` は、今は
`ScreenSpaceReflectionRenderPass.cpp:100-134, 205-222` と `ScreenSpaceReflectionCompositeRenderPass.cpp`、
`SSAORenderPass.cpp` が使っている。SSR はパスの中で SceneColor をコピーしてから compute で読むので、手動バリアで
状態を往復させ、最後にグラフが覚えている状態へ戻している。グラフの宣言と合っているうちは壊れない。ただし宣言を変えると、
before-state の食い違い (id=527 など) が出やすい。

## やること
- SSR をコピーのパスと compute のパスに分ける (コピーは ReadAsCopySource / WriteAsCopyDest で宣言する) など、
  手動バリアをグラフの宣言に置き換える案を出す。SSAO も同じく見る。

## 完了条件
- SSR / SSAO パスに手動の ResourceBarrier が残らない (残すならその理由をコメントに書く)。
- PBRApp Debug でデバッグレイヤーに新しい id が出ない (`ssr-roughness-blur.py`、`pso-rhi-ssao.py --config Debug`)。
