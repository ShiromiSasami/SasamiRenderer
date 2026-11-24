---
title: 水彩の段W2 (手ぶれ・ドライブラシ・ToonApp UI) とハードコントラスト段P1/P2
status: verify
agent: any
model: 
auto: false
priority: 2
created: 2026-11-08
updated: 2026-11-24
source: "20261023-todo011.md の残り (段W1 は 2026-11-08 に完了)"
---

## 背景

`20261023-todo011.md` の計画のうち、段W1 (水彩ポストプロセス `render.watercolor`) だけを 2026-11-08 に実装した。残りをここに移す。
計画そのものは承認済み (2026-11-07 の回答)。

## やること

- 段W2: 紙のノイズで UV をずらす手ぶれ (wobble)、ドライブラシ。ToonApp の UI に水彩のチェックボックスとパラメータを出す。
- 段W1 の残り: 紙の模様が画面に固定されているので、カメラが動くと紙だけ止まって見える (時間方向の一貫性は Bousseau 2006 の主題で、未対応)。
- 段P1: `toon preset hard` (bandSoftness≈0、shadowFloor 低め、ToonSettings に shadowTint を追加、太い輪郭、depth rim 強め)。
- 段P2: 影の領域だけにスクリーン空間のハーフトーン (ドット/斜線)。出典は二次情報 1 件のみなので 2 件目を探してから進める。

## 完了条件

- 各段を ToonApp Release で on/off 撮影して確かめ、AGENTS.md に記録する。

## 結果 (2026-11-21 自動実行)

段W2 と段P1 を実装した。段P2 (ハーフトーン) と紙の時間方向の一貫性は `20261121-toon-halftone-paper-coherence.md` に分けた。

- W2: `render.watercolor wobble=<px> wobblescale=<px> dry=<0..1>` (既定 0 / 48 / 0 で W1 と同じ画)。
  手ぶれは色と深度の参照位置を低周波の値ノイズ 2 本でずらす (Bousseau 2006 4 節の wobbling。紙の勾配ではなくノイズを使う)。
  ドライブラシは、細かい紙の高さがしきい値を下回る所で紙色を出す。しきい値は平坦部で dry×0.15、エッジで dry×0.6 (MNPR の dry brush を参考にした、こちらで決めた規則)。
- ToonApp の「Toon Shading」タブに Watercolor セクション (チェックボックスと全パラメータ) と「Shadow Tint」を足した。
- P1: `ToonSettings::shadowTint` (LightCB の末尾に u_toonShadowTint)。方向ライトのトゥーン拡散に、影の床で最大・明部で 1 になる色を掛ける (`ToonTintRamp`)。(1,1,1) なら従来の画。間接光と点光源・スポットには掛けていない。
  `toon shadowTint=r,g,b`、`toon preset hard` (2 段、softness 0.002、floor 0.12、影色 0.55,0.35,0.95、rim 0、depth rim 16 px × 1.2、輪郭 4 px)。値は目で決めた。
  hard は hull 輪郭の px を 4 にする。他のプリセットは、px が 4 のままのときだけ 2 に戻す (`toon.outline px=` で決めた幅は残る)。
- 確認したこと: ToonApp Release のビルド成功、Watercolor_PS / DeferredLighting_PS を dxc (ps_6_0) でコンパイル成功。実行・撮影はしていない。

## 動作確認

1. ToonApp Release をビルドする (`Tools/Build/build-app.ps1 -App ToonApp -Configuration Release`)。
2. ToonApp Release を起動し、パイプから次を送ってそれぞれ撮影する。
   - `toon preset default` と `toon preset hard`: hard では明暗が 2 段のほぼ硬い境界になり、影側が紫寄りに色づき、輪郭が太くなる。返答に `outlinePx=4.0`、default に戻すと `outlinePx=2.0`。
   - `toon shadowTint=1,1,1` を hard の後に送る: 影の色づきが消え、形は hard のまま。
   - `toon.outline px=3` の後に `toon preset anime`: 返答が `outlinePx=3.0` のまま。
   - `render.watercolor 1` と `render.watercolor 1 wobble=4`: wobble ありでは輪郭が手描きのように揺れる。紙の模様は動かない。
   - `render.watercolor 1 dry=0.6`: エッジ付近に紙色のかすれが出る。dry=1 で輪郭の暗化が白く抜けすぎないか見る (レビューで指摘された点。抜けすぎるなら係数を見直す)。
   - `render.watercolor 1 wobble=0 dry=0` が W1 の画 (Build/keep/watercolor_w1_on.png と同じ条件) と一致すること。
3. ToonApp の「Toon Shading」タブを開き、Watercolor のチェックボックスでパラメータが出ること、Shadow Tint の色で影の色が変わること (マウス操作なので目視)。
4. 確かめた結果を AGENTS.md の Watercolor W2 / Toon P1 の行に追記する (今は "NOT run" と書いてある)。

## 自動実行メモ (2026-11-21 19:22)

動作確認のセッション 435237b08398 が結論を書かずに終わったので waiting にしました。結果は https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/435237b08398 で確かめてください。

## 回答 (2026-11-23 01:10、Work Hub から)

一覧の「承認」で、書かれている内容のまま承認しました

## 自動実行メモ (2026-11-23)

回答 (承認) を受けて再開した。実装は 2026-11-21 のまま残っていることを確かめた
(Watercolor_PS.hlsl に wobble / dry、PBR_BRDF.hlsli・LightCBData.h・DebugToonCommands.cpp・ToonApp.cpp に shadowTint)。
完了条件の「ToonApp Release で on/off 撮影」はまだ済んでいないため、コードは変えずに status を verify に戻した。
上の「動作確認」の手順をそのまま使う。段P2 (ハーフトーン) は `20261121-toon-halftone-paper-coherence.md` 側で扱う。

## 動作確認の結果 (2026-11-24)

結論は todo に戻す。P1 と W2 の手ぶれは期待どおりだが、dry=1 で輪郭が白く抜けすぎる (手順に「抜けすぎるなら係数を見直す」とある)。
手ぶれにも縦の段差が出ている。コードは変えていない。

- ビルド: `build-app.ps1 -App ToonApp -Configuration Release` が成功した (36.6 s)。
- 起動: run-wsl.ps1 -Headless -Pipe Verify.W2、app.ui hide、camera target 0,1.5,-7.5 yaw 0 pitch 0.15。撮影は Build/tmp/verify_w2/。確認後にこのプロセスだけ終了した。
- P1 (合格)
  - `toon preset hard` の返答は bandCount 2、softness 0.002、floor 0.12、shadowTint 0.55,0.35,0.95、rim 0、depthRim 16 px x1.2、outlineWidth 0.035、outlinePx=4.0。default に戻すと outlinePx=2.0。
  - p_hard.png は p_default.png より輪郭が太い。明暗は硬い 2 段になり、立方体と球の影側は紫寄りになった。
  - hard の後に `toon shadowTint=1,1,1` を送ると、形と輪郭は hard のまま影の紫味だけが消えた (p_hard_notint.png)。
  - `toon.outline px=3` の後に `toon preset anime` を送ると、返答は outlinePx=3.0 だった。
- W2 の W1 一致 (合格): `render.watercolor 1 wobble=0 dry=0` (w_w1.png) と `render.watercolor 1` (w_on.png) は imgdiff で changed 0%、maxAbs 0 だった。
  Build/keep/watercolor_w1_on.png とは changed>8 が 52% あるが、カメラ位置が違うためで (keep の方が引きの構図)、同じ条件の撮り直しではない。
- 手ぶれ wobble=4 (一部不合格)
  - 輪郭と地平線は低周波でうねり、手描き風になった (w_wobble4.png)。
  - 問題は 2 か所。地平線の x≈130 で、輪郭が縦に約 5 px ずれる段差が出た (crop_wobble_step.png)。画面下端の帯にも、ブロック状の段差がある。
  - ValueNoise はセル境界で連続のはずなので、段差の原因は未特定。
  - 紙の模様は `PaperHeight(input.pos.xy, ...)` で画面座標から作るため、手ぶれでは動かない。これはコードで確かめただけで、2 枚の画像の比較はしていない。
- ドライブラシ (不合格)
  - dry=0.6 (w_dry06.png) では、エッジに紙色のかすれが点々と出た。空や床の平坦部にも白い点が散っている。
  - dry=1 (w_dry1.png) では、すべての輪郭が幅 2〜4 px の白いふちに置き換わった。輪郭の暗化は残らず、白く抜けすぎている (crop_dry1_cube.png)。
  - 原因の候補はしきい値で、エッジでは dry×0.6 に達し、紙の高さ hDry の半分以上を超える (Watercolor_PS.hlsl:176)。これは推測で、係数を変えての確認はしていない。
- 手順 3 (ToonApp の Toon Shading タブの Watercolor チェックボックスと Shadow Tint の色): マウス操作が要るため未確認。ユーザーに確かめてほしい。
- AGENTS.md: W2 / P1 の行に、この実行結果を追記した。

次にやること: ドライブラシの係数を見直す (dry=1 でも輪郭の暗化が残るように)。手ぶれの段差の原因を調べる。直したら撮り直す。

## 修正 (2026-11-24 自動実行)

前回の動作確認で出た 2 点を `Shaders/Effects/PostProcess/Watercolor_PS.hlsl` だけで直した。P1 は合格済みなので触っていない。

- 手ぶれ: オフセットを値ノイズから `WobbleOffset` に替えた。軸ごとに、軸に沿わない 3 方向の平面波を足す (波長は wobblescale の 2 / 2.9 / 4.3 倍、振幅の合計 1)。
  値ノイズは、隣り合う格子値の差が大きいとセルの中央で急に変わり、格子が画面の軸にそろう。段差とブロック状の帯はこれが原因と推測した (確かめてはいない)。
  傾きの最大は約 2.5 × wobble / wobblescale px/px で、wobble 4・scale 48 なら 0.2。
- ドライブラシ: しきい値を dry × lerp(0.04, 0.35, edge) にした (前は dry × (0.25 + 0.75 edge) × 0.6)。hDry の中央値は 0.5 付近なので、エッジでも中央値を超えない。
  抜けた画素も顔料を 15% 残す (`lerp(colour, sheet, bare * 0.85)`) ので、輪郭の暗化は途切れた線として残る想定。
- レビューを受けて足したこと: 手ぶれの振幅を 0.35 × wobblescale で頭打ちにした (傾きが 1 を超えると像が折り返すため。UI は wobble 16・scale 1 まで許す)。
  RenderSettings.h の wobbleScalePx のコメントを波長の説明に直した。同じ wobblescale=48 でも揺れの周期は前より 2〜4 倍長い。
- 未確定のこと
  - 段差の原因は確かめていない。値ノイズの傾きは wobble 4・scale 48 で 0.25 程度と見積もられ、それだけで 5 px の段差を作れるかは疑わしい。
    地平線 (空の深度 0 と遠景の境界) で LoadDepth が最近傍で読むことや、画面端のクランプが原因の可能性もある。撮り直して段差が残るなら、そちらを調べる。
  - ドライブラシは dry に対して強く非線形になる見積もり (完全エッジで抜ける割合が dry=1 で約 12%、dry=0.5 で約 0.5%)。スライダーの下半分でほぼ変化がないなら曲線を見直す。
- 確認: dxc ps_6_0 -WX でコンパイル成功 (シナリオ)。ToonApp の実行と撮影はしていない。
- AGENTS.md の W2 の行を新しい規則に書き換え、修正内容を追記した。

## 動作確認

1. シナリオ: `python -I .claude/scenarios/20261108-watercolor-w2-toon-hard.py` が終了コード 0 で終わる (dxc でのコンパイルと、手ぶれ・ドライブラシの式があることを確かめる)。
2. ToonApp Release をビルドし (`Tools/Build/build-app.ps1 -App ToonApp -Configuration Release`、シェーダーは実行時に再コンパイルされる)、前回と同じ条件で起動・撮影する
   (run-wsl.ps1 -Headless、`app.ui hide`、カメラ target 0,1.5,-7.5 yaw 0 pitch 0.15)。
   - `render.watercolor 1 wobble=4`: 輪郭と地平線がなめらかにうねる。地平線の x≈130 付近の縦 5 px の段差と、画面下端のブロック状の段差がない。
   - `render.watercolor 1 dry=0.6`: 空や床の平坦部に白い点がほぼない。エッジにだけかすれが出る。
   - `render.watercolor 1 dry=1`: 輪郭の暗化が残り、ところどころ途切れる程度。白いふちには置き換わらない。
   - `render.watercolor 1 dry=0.5`: かすれが目で分かるか (分からなければ dry の曲線を見直す)。
   - `render.watercolor 1 wobble=16 wobblescale=8`: エッジが二重・鏡像にならない (振幅の頭打ち)。
   - `render.watercolor 1 wobble=0 dry=0` が `render.watercolor 1` と imgdiff で一致する (分岐を飛ばすので変わらないはず)。
3. ToonApp の「Toon Shading」タブの Watercolor チェックボックスと Shadow Tint はマウス操作が要るため、ユーザーに目で確かめてもらう (前回から未確認)。
4. 結果を AGENTS.md の Watercolor W2 の「Fix 2026-11-24」の行に追記する (今は "NOT run")。
