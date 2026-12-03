---
title: 流体 V2 — 流体種別「霧・靄」を追加する (どの霧を作るかの確認待ち)
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-02
updated: 2026-12-02
source: 20260729-todo204.md (流体 V2 残り) から分割。2026-11-08 の回答で「霧・靄から作る」
---

## 背景
親タスク `20260729-todo204.md` で、水以外の流体種別は霧・靄から作ると決まった。
ただし霧・靄の一部はもう入っている。どれを新しく作るかで設計が変わるので、着手前に確認する。

今あるもの (2026-12-02 にコードで確認)。
- 水面に沿う霧: `WaterFogSheet` (FG-1、`20261109-water-fog-sheet.md`、done)。2D の密度と速度を風で流し、VolumetricFog の媒質に足す。水面が無いアプリでは動かない。
- 空間全体の一様な霧とハイトフォグ: VolumetricFog (`Docs/Notes/volumetric-fog.md`)。流体として動くわけではない。
- 3D の煙: `SmokeVolumeSim` (Stam 1999 の格子流体、`Source/Renderer/Fluid/SmokeVolumeSim.h:42`)。
  温度モード (`smoke.buoyancymode 1`) の力は `-densityWeight * rho + beta * (T - Tamb)` (`Shaders/Compute/Fluid/SmokeVolume_CS.hlsl:320`) なので、
  `smoke.temperature 0 <alpha> 0 <cooling>` と `smoke.look speed=0` で「自重で沈んで床を這う霧」は今のコマンドの組み合わせでも出せるはず (未確認、実行していない)。
  描画は煙の raymarch (`SmokeVolume_PS.hlsl`) で、VolumetricFog とは別。

## 判断してほしいこと

### 霧・靄の種別として、どの霧を作りますか
- [ ] 地面を這って流れる重い霧 (ドライアイスや谷霧)。SmokeVolumeSim の温度モードを土台に、プリセットと霧向けの見た目 (薄く白い散乱) を足す。最も安い
- [ ] 広い範囲をゆっくり流れる靄。VolumetricFog の密度を風で運ぶ低解像度の 3D 場を新しく作る。シーン全体に効くが新規実装が大きい
- [x] 両方 (地面を這う霧を先に作る)
- [ ] 今は進めない

## 回答 (2026-12-02 23:37、Work Hub から)

- 霧・靄の種別として、どの霧を作りますか: 両方 (地面を這う霧を先に作る)
