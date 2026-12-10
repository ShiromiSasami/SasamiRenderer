---
title: ボリューメトリックフォグ: 履歴の棄却と点・スポットの影、多数ライトのクラスタリング
status: doing
agent: any
model: 
auto: false
priority: 2
created: 2026-12-05
updated: 2026-12-10
source: "2026-12-05 棚卸しで 20261103-todo235 から分割 (VF)。元は 2026-11-03 Discord"
---

## 済み (`Docs/Notes/volumetric-fog.md`)
- VF-1a: ピクセルごとのレイマーチ高さフォグ (`VolumetricFogRenderPass`、Skybox の後)。`render.fog on|off density= falloff= base= albedo= g= dist= steps= sun= ambient= shadows=`。Sponza 1264x681、48 ステップで 0.28 ms。
- VF-1b: froxel (`FroxelFogVolume` 160x90x64 RGBA16F、`VolumetricFogInject_PS`、`render.fog froxel|march`、`noise=0..1`)。0.36-0.37 ms → 0.07 ms。
- VF-1c: 時間再投影 (黄金比 + 列ごとの IGN ジッタ、RGBA16F ピンポン履歴、5% ブレンド、`render.fog temporal=0|1 blend=`)。0.067-0.079 ms。
- VF-2: 点・スポットの散乱 (`render.fog local=`、影なし)。
- VF-1c-2 (2026-12-10): 列方向 3 スライスの近傍クランプで履歴を棄却する (`render.fog reject=0|1`)。ライトを動かした直後と収束後の差 (changed>8) は reject=1 で 1.0%、reject=0 で 98.9%。0.215 ms 対 0.217 ms。
- VF-2b (2026-12-10): 局所影アトラスを t8 に結び、点・スポットの散乱に 1 タップの影を掛ける (`render.fog localshadows=0|1`)。on/off の差 3.2% (ノイズ床 0.06%)。0.215 ms 対 0.154 ms。
- VF-2c (2026-12-10): froxel の列ごとにライトの range 球とレイの区間を求めて間引く (`render.fog cull=0|1`、上限 32 灯)。on/off の差 0.03%。小さい点光源 24 灯を足して 0.309 ms 対 0.337 ms。

## 残り
- なし (限界はノートに書いた。PCF なし、2D の履歴クランプなし、march 経路は間引かない、DX12 のみ)。

参考 (要約のみ、原典は未読): Hillaire 2015 Frostbite、Wronski 2014、Bauer 2019、Hillaire 2020 UE 大気、Mueller 2026 Smolder。

## 完了条件
- ゴーストが出る動きで、棄却の on/off の画像差分とコスト (ms) を出す。点・スポットの影は on/off の画像差分で確認する。

## 動作確認

```verify
python -I .claude/scenarios/volumetric-fog-reject-local-shadows.py --build --launch
```

PBRApp Release を新しいセッションで起動し、Sponza の回廊に影付きの点光源 1 灯とスポット 1 灯を置いて、次を判定する (PBRApp が起動していないこと)。最後の行が PASS で終了コード 0 になる。

### VF-1c-2 履歴の棄却
- `render.fog` の応答に `reject=1` が出て、`reject=x` は ERR になる。
- 点光源を -4,3,0 から 4,3,0 へ動かした直後の画像と、収束後の画像の差 (changed>8) が、reject=1 のほうが reject=0 より小さい (前回は 1.0% 対 98.9%)。
- `-- gpu VolumetricFog ms` の all on と reject=0 が出る (判定しない)。

### VF-2b 点・スポットの影
- 点光源 0 が影のスロットを持つ (`shadow=1`)。
- localshadows=0 と 1 の画像差が max(1%, ノイズ床の 3 倍) を超える (前回は 3.2%)。

### VF-2c 列ごとのライトの間引き
- cull=0 と 1 の画像差が同じ閾値以下になる (前回は 0.03%)。
- 小さい点光源 24 灯を足したときの cull=1 / cull=0 の ms が出る (判定しない)。

目視 (任意): `Build/tmp/volumetric_fog_reject/` の `on_a.png` と `localshadows_off.png` を比べ、アーチの下の散乱光が影ありで暗いこと。`moved_now_reject0.png` は前の位置の光が白く残り、`moved_now_reject1.png` は `moved_converged.png` に近いこと。
