---
title: "PerfLab 段3b: BC と RGBA8 テクスチャの描画 GPU ms と画像差"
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
- 段3a の `TextureUploadCase` (`Source/Application/Diagnostics/TextureUploadCase.cpp`) の続き。Bistro の BC 圧縮 DDS をそのまま使う描画と、
  RGBA8 に展開して使う描画で、同じカメラのフレーム合計 GPU ms (サンプリング帯域の差) を比べる。
- 画像差を取る (BC を bcdec で展開した RGBA8 と一致するはず。sRGB の扱いを確かめる)。

## 完了条件
- PerfLabApp に BC vs RGBA8 の描画ケースがあり、Release で 1 回以上計測して `Docs/Notes/perflab.md` に記録してある。
- 2 つの描画の imgdiff 結果が記録してある。

## メモ
- SceneSubmitter は BC チェーンがあれば BC を上げ、失敗時に RGBA8 に落ちる (`SceneSubmitter.cpp` 200 行付近)。RGBA8 を強制する切り替えが要る。
- 未決: BC7/BC1 エンコーダを同梱するか (ライセンス確認のうえ選ぶ)。エンコード時間の比較はそれまで後回し。

## 統合
2026-12-09 に `20261209-merge-perflab-rest.md` の段 1 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
