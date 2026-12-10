---
title: "描画解像度の分離・ジッタ・モーションベクターを DX11 / Vulkan / OpenGL にも入れる"
status: done
agent: any
model: 
auto: false
priority: 4
created: 2026-12-03
updated: 2026-12-09
source: "20260823-todo198 の残り (DX12 だけの実装は負債、AGENTS.md の Renderer policy)"
---
## やること
- `RendererTemporalUpscale.cpp` の `BeginTemporalUpscaleFrame` は DX12 のラスタ経路だけで動き、ネイティブ 3 バックエンドは `Render()` の先頭で戻るので何も効かない。
- 各バックエンドで、シーンのターゲットを出力 x renderScale で作り、トーンマップで拡大する。ジッタは CameraState に入っているので、バックエンドが `GetPV()` を使っていれば効くかを確かめる。
- モーションベクターのパスと mip bias を各バックエンドに移す。

## 完了条件
- `render.upscale 0.5 1 1` が各バックエンドで render=出力/2・mvActive=1 を返し、画像が全体にぼやける (隅に縮まない)。
- `.claude/scenarios/20260823-todo198.py --config Release_DX11 | Release_Vulkan | Release_OpenGL` で PASS する (今のシナリオは exe.log の場所と Debug 判定を DX12 前提で書いているので、合わせて直す)。

## 統合
2026-12-09 に `20261209-merge-temporal-upscale-rest.md` の段 5 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
