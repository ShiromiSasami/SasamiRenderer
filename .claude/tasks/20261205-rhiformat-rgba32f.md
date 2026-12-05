---
title: "RhiFormat に R32G32B32A32Float を足し、影 AlphaMask PSO を IRhiDevice で作れるようにする"
status: todo
agent: any
model: 
auto: true
priority: 3
created: 2026-12-05
updated: 2026-12-05
source: "20260917-todo083.md の影 PSO 組の作業中に見つけた"
---
影の AlphaMask PSO (`ShadowAlphaMask` / `ShadowAlphaMaskD16`) は頂点入力 COLOR が RGBA32F で、`RhiFormat` (`RhiTypes.h`) に R32G32B32A32Float が無いため、`RenderPipelineStateCache.cpp` で D3D12 desc のまま残っている。

## やること
- `RhiFormat` に R32G32B32A32Float を足し、DX12 / DX11 / Vulkan / OpenGL の各バックエンドの変換表に対応を入れる。
- `ShadowAlphaMask` / `ShadowAlphaMaskD16` と cull 変種を `CreateRhiGraphicsPipeline` で作る (`Shadow` 組と同じやり方)。

## 完了条件
- 4 バックエンドがビルドでき、`pso-rhi-shadow.py` に AlphaMask の確認を足して Release / Debug で PASS。
