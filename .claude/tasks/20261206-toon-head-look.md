---
title: "トゥーンの頭まわりの見た目の残り (網点境界・髪のシフトテクスチャ・キャラのブルームマスク)"
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-06
updated: 2026-12-09
source: "20261021-todo059 から分割"
---
`20261021-todo059.md` の残りのうち、見た目の項目。どれも描画の変更なので、オン・オフの切り替えと画像の差分を先に用意する (AGENTS.md の Renderer policy)。

- [ ] 球面法線 (toon.headnormal) で顔に網点状の境界が出る。anime プリセットの帯がしきい値付近で広がるためと推測されている (未確認)。
- [ ] 髪のエンジェルリングにシフトテクスチャ (Scheuermann の per-strand shift) が無く、輪の縁が均一。
- [ ] キャラ用のマテリアル単位の発光/ブルーム強度マスク (`20261020-todo058.md` の A ブルームの残り) と、そのネイティブ経路。
- メモ: vroid.scene は Sponza 内で、光の pitch が低いと全面影 (gbuffer 6 が黒) になり specular 系の差分が 0 になる。光の検証は `light.dir 0 80`。
- メモ: ToonApp のキャラは 2026-12-06 からスキンモデルで、既定では頭が揺れる。画像を比べる前に `toon.character sway=0 time=0` で止める。

## 統合
2026-12-09 に `20261209-merge-toon-rest.md` の段 4 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
