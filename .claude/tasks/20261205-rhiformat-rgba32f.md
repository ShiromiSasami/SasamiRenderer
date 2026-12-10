---
title: "RhiFormat に R32G32B32A32Float を足し、影 AlphaMask PSO を IRhiDevice で作れるようにする"
status: done
agent: any
model: 
auto: true
priority: 3
created: 2026-12-05
updated: 2026-12-09
source: "20260917-todo083.md の影 PSO 組の作業中に見つけた"
---
2026-12-07: 1 つ目の「やること」(RhiFormat と 4 バックエンドの変換表) は todo083 のワイヤ / トゥーン輪郭の組で済ませた (`RhiTypes.h` の `R32G32B32A32Float`、DX12 / DX11 の `ToDxgiFormat` 系、Vulkan `VK_FORMAT_R32G32B32A32_SFLOAT` とアップロードの 16 B、OpenGL `GL_RGBA32F`)。残りは 2 つ目の ShadowAlphaMask 組の移行。頂点属性の書き方は `RenderPipelineStateCache.cpp` の `meshAttributes` (ToonOutline / Wireframe) を使い回せる。

影の AlphaMask PSO (`ShadowAlphaMask` / `ShadowAlphaMaskD16`) は頂点入力 COLOR が RGBA32F で、`RhiFormat` (`RhiTypes.h`) に R32G32B32A32Float が無いため、`RenderPipelineStateCache.cpp` で D3D12 desc のまま残っている。

## やること
- `RhiFormat` に R32G32B32A32Float を足し、DX12 / DX11 / Vulkan / OpenGL の各バックエンドの変換表に対応を入れる。
- `ShadowAlphaMask` / `ShadowAlphaMaskD16` と cull 変種を `CreateRhiGraphicsPipeline` で作る (`Shadow` 組と同じやり方)。

## 完了条件
- 4 バックエンドがビルドでき、`pso-rhi-shadow.py` に AlphaMask の確認を足して Release / Debug で PASS。

## 統合
2026-12-09 に `20261209-merge-rhi-pso-rest.md` の段 1 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
