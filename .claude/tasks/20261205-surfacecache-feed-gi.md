---
title: サーフェスキャッシュの照度を GI プローブの焼き込みに使う
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-05
updated: 2026-12-09
source: "20260902-todo114 の残り 4 (2026-11-08 ユーザー回答「低減案 4 つすべてを使う」) から分けた"
---

## 背景

屋根の縞の低減案のうち「サーフェスキャッシュ」を、todo114 から別の作業として分けた。
サーフェスキャッシュは S2 (`20261111-surfacecache-s2`) で、太陽の直接光を SWRT でカードに焼いてデバッグ表示するところまでできている。
GI プローブの焼き込み (`Shaders/RayTracing/GI/GI_ProbeUpdate_CS.hlsl`) は、レイが当たった点を `ShadePBRAtHit` でその場で照らしている。
ここでカードの照度を引けば、当たり点の直接光と多重反射をキャッシュから取れる (Lumen の radiance cache と同じ考え方)。

## やること

1. 着手前に、AGENTS.md の Evidence-Based Implementation に従って、先行例 (Lumen の surface cache と final gather、DDGI) から短い計画を書く。
2. 焼き込みのレイの当たり点でカードの照度を引く経路を足し、今の `ShadePBRAtHit` と切り替えられるようにする。
3. 同じ視点の画像差分で、屋根の縞 (`.claude/scenarios/gi-probe-normal-bias.py` の視点) と全体の明るさがどう変わるかを確かめる。

## 完了条件

- 切り替えのコマンドがあり、切り替え前後の画像差分と焼き込み時間が `Docs/Notes/lightmap-surface-cache.md` に記録されている。
- PBRApp の Debug / Release がビルドでき、Debug の D3D12 debug layer に既知以外のメッセージが出ない。

## メモ

- todo114 の 2026-12-05 の計測では、屋根の黒い四角はプローブ分類が原因だった。この作業で縞が消えるとは限らない。
- SWRT は DX12 のみ (負債)。

## 統合
2026-12-09 に `20261209-merge-surface-cache-rest.md` の段 2 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
