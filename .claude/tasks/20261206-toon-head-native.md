---
title: "トゥーンの頭まわり (顔影・髪・頭の球・前髪影・スキンのアウトライン) をネイティブ DX11/Vulkan/GL に載せる"
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-12-06
updated: 2026-12-09
source: "20261021-todo059 から分割"
---
`20261021-todo059.md` の残りのうち、ネイティブ経路の項目。

- [ ] SDF 顔影、髪のエンジェルリング、頭の球の法線、前髪影はネイティブ DX11/Vulkan/GL 経路に無い (todo059 の時点の記録。着手時に各バックエンドのライティングシェーダーで確かめ直す)。
- [ ] スキンメッシュの反転ハル (`ToonOutlineSkinned_VS`、`SkinnedToonOutline` PSO、`drawSkinnedOutlineItems`) は DX12 だけ。2026-12-06 に足したもので、ネイティブ経路はスキンのキャラに輪郭線を描かない。
- 参照: `Docs/Notes/toon.md` の Head-bone follow の項。

## 統合
2026-12-09 に `20261209-merge-toon-rest.md` の段 5 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
