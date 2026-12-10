---
title: gpucheck で窓の外の風と実行時風源を CPU と GPU で比べる
status: done
agent: claude
model: claude-opus-5-5
auto: false
priority: 3
created: 2026-12-05
updated: 2026-12-09
source: 20261108-wind-smoke-runtime の実装レビュー (2026-12-05)
---

- S2 で `WindParticleStep_CS` に keepOutside / outsideWind / 風源 (sources[8]) を足したが、`voxel.wind.fx gpucheck`
  (`WindParticleGpuCheck.cpp`) はこれらを渡さないので、GPU 側の新しい分岐を粒子の状態で CPU と比べる確かめ方が無い。
- gpucheck に、風源の範囲内で粒子が窓の境界を越えるケースを足し、同じパラメーターで生存数と位置・速度を比べる。
  CPU 側はグリッド内の風源を `DynamicWindAugmentedField` で足すので、GPU の sourcesInside=1 と同じ足し方になるよう揃える。

## 完了条件
- gpucheck に外の風と風源を入れる指定があり、aliveMismatch=0 で位置の誤差が既存のケースと同じ程度に収まる。

## 統合
2026-12-09 に `20261209-merge-wind-rest.md` の段 1 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
