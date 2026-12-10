---
title: "テンポラルアップスケール用 mip bias を OpaqueGBuffer 以外の経路にも効かせる"
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-03
updated: 2026-12-09
source: "20260823-todo198 の残り (Docs/Notes/temporal-upscaling-prereqs.md の「制限」)"
---
## やること
- `LightCB::u_temporalParams.x` (log2(描画幅 / 出力幅)) は `GBUFFER_MIP_BIAS` を定義した `OpaqueGBuffer_PS.hlsl` だけが使う。
- `GBufferEncode.hlsli` を include する他のシェーダー (メッシュシェーダー、Crowd、クラスタ描画など) と、フォワード経路 (透過・トゥーン) にも同じ bias を入れる。
- LightCB を bind していないシェーダーは、bias をどこから渡すかを決める。

## 完了条件
- `render.upscale 0.5` のとき、対象の経路のテクスチャが scale 1 と同じ細かさの mip を選ぶ (画像差か RenderDoc で確かめる)。
- scale 1 のときは画像が変わらない。

## 統合
2026-12-09 に `20261209-merge-temporal-upscale-rest.md` の段 3 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
