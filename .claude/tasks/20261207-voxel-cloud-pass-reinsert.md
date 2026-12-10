---
title: "ボクセル雲の GPU パスをプリセットの組み直し後もグラフに戻す"
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-07
updated: 2026-12-09
source: "20261117-voxel-cloud-gpu の実装レビュー (設計)"
---

`VoxelCloudRenderPass` は FluidApp のコマンドの状態 (`VoxelCloudCommand.cpp`) が持ち、`cloud.voxel gpu on` で
`AddRenderPassAfter` を使ってグラフに差している。レンダープリセットの切り替えやパスビルダーの編集で
`RenderEngine::ClearPasses` が走ると (`Source/Renderer/Runtime/RendererPassSequence.cpp` の
`EnsureTaggedPassesInserted` が戻すのはエンジンが持つパスだけ)、雲のパスはグラフから外れる。
`cloud.voxel status` はそのあとも gpu=on と答え、`cloud.voxel gpu on` を打ち直すまで雲は描かれない。

## やること

- 外れたことを検出して戻す方法を決める (毎フレームかコマンド時に graph を見て差し直す、エンジン側に
  アプリ所有パスを戻す仕組みを足す、など)。
- status に inGraph を出す。

## 完了条件

- FluidApp で `cloud.voxel gpu on` のあとプリセットを切り替えても、`render.passes list` に VoxelCloud が残る (または status が外れたことを示す)。

## 統合
2026-12-09 に `20261209-merge-voxel-rest.md` の段 5 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
