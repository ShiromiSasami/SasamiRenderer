---
title: "GPU の表面 + crossing parity の充填手順を SceneVoxelization と SmokeSolidLink で共有する"
status: done
agent: any
model: 
auto: false
priority: 4
created: 2026-12-06
updated: 2026-12-09
source: 20261004-todo087.md の実装レビュー
---
`SmokeSolidLink::BuildLocal` (`Source/Application/Debug/SmokeSolidLink.cpp`) は、GPU ボクセライザーの初期化、表面、crossing parity の内側、
`CountParityLeakRows`、`OrWith` の順で組み立てており、同じ流れを `SceneVoxelization::Run` (`Source/Renderer/Voxel/SceneVoxelization.cpp:65,95`) も持つ。
充填方式やエラー処理を変えるとき両方を直す必要がある (2026-12-06 の実装レビューで設計レビュアーが指摘、未着手)。

## やること
- 格子の desc と三角形を受け取り、surface / solid の占有格子と leakRows を返す処理を `Renderer/Voxel` に 1 つ置き、両方から呼ぶ。

## 完了条件
- 両方が共有の処理を使い、`voxel.selftest`、`voxel.scene ... solid`、`.claude/scenarios/smoke-solid-follow.py --launch --bistro` が通る。

## 統合
2026-12-09 に `20261209-merge-voxel-rest.md` の段 4 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
