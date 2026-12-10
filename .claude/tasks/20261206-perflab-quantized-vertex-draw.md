---
title: "PerfLab 段1c: 20 B 量子化頂点の GPU 入力レイアウトと描画 GPU ms"
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-12-06
updated: 2026-12-09
source: "20261024-todo052 (PerfLabApp) の残りを分けた (2026-12-06)"
---
## やること
- 段1b の `MeshQuantizeCase` (`Sample/PerfLabApp/Cases/VertexQuantizer`) が作る 20 B 頂点 (位置 unorm16・法線 oct int16・色 unorm8・UV half) を、
  GPU の入力レイアウトとして描けるようにし、VS で 48 B 相当に復元する。
- 48 B と 20 B の描画を同じカメラで比べ、フレーム合計の GPU ms (段2d と同じく 1 パスのスコープではなくフレーム合計) を記録する。
- Dragon 入力 (112 MB でロードが重い) も候補。

## 完了条件
- PerfLabApp に 48 B vs 20 B の描画ケースがあり、Release で 1 回以上計測して `Docs/Notes/perflab.md` に記録してある。
- 画像差 (imgdiff) で、量子化による見た目の差が誤差の範囲かを確かめてある。

## メモ
- 描画の変更なので、AGENTS.md の Evidence-Based Implementation に従い、先に既存手法 (meshoptimizer の量子化ガイド等) からの短い計画を書く。
- DX12 以外のバックエンドで入力レイアウトとタイムスタンプが使えるかは未確認。DX12 だけなら負債として明記する。

## 統合
2026-12-09 に `20261209-merge-perflab-rest.md` の段 2 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
