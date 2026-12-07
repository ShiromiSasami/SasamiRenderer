---
title: ガウシアンスプラットのソートを GPU に移し、DX12 以外でも描く
status: todo
agent: any
model: claude-opus-5-5
auto: false
priority: 3
created: 2026-12-07
updated: 2026-12-07
source: 20261111-gaussian-splat-load の実装中に見つけた続き
---

## 背景

`20261111-gaussian-splat-load` で入れた GaussianSplats パスは、ソートが CPU の基数ソートで、DX12 専用 (インライン SRV に GPU アドレスを渡す) になっている。
詳細は `Docs/Notes/gaussian-splatting.md` の「負債と未確認」。

## やること

1. 実シーン (数百万点) で CPU ソートの時間を測り、カメラを動かしたときのフレーム時間への影響を確かめる。
2. GPU の基数ソート (UnityGaussianSplatting (MIT) の DeviceRadixSort の構成を設計参照) に置き換えるか、CPU ソートを別スレッドに移すかを決めて実装する。
3. DX11 / Vulkan / OpenGL でもバッファを SRV として渡せる形に直し、描けるようにする。

## 完了条件

- 実シーンでカメラを動かしても、ソートによるフレームの遅れが測れる程度に減っている (前後の数値を記録する)。
- DX12 以外のバックエンドで `splat load` がエラーにならず描ける。

## 未確認・判断が要る点

- GPU ソートと別スレッドの CPU ソートのどちらにするか (1. の計測で決める)。
