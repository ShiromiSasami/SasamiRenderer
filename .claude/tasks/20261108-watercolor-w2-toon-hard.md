---
title: 水彩の段W2 (手ぶれ・ドライブラシ・ToonApp UI) とハードコントラスト段P1/P2
status: done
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

## 動作確認の結果 (2026-11-24 2回目)

結論は todo に戻す。手ぶれの修正は合格だが、手順 2 の「dry=0.5 でかすれが目で分かるか (分からなければ dry の曲線を見直す)」を満たさない。
dry=0.5 で変わる画素は約 26 px (0.003%) で、目では分からない。dry=0.6 でも約 70 px しかなく、スライダーの下半分はほぼ効かない。

- シナリオ: `python -I .claude/scenarios/20261108-watercolor-w2-toon-hard.py` は exit 0。6 項目すべて OK (dxc ps_6_0 -WX、WobbleOffset、振幅の頭打ち、旧値ノイズの削除、dry しきい値 lerp(0.04, 0.35, edge)、bare の顔料残し)。
- ビルド: `Tools/Build/build-app.ps1 -App ToonApp -Configuration Release` は「OK ToonApp Release Build in 41.9 s」。
- 撮影: run-wsl.ps1 -Headless -Pipe Verify.W2b、`app.ui hide`、カメラ target 0,1.5,-7.5 yaw 0 pitch 0.15。画像は Build/tmp/verify_w2b/ (1264x681)。
  比較は `Tools/Debug/imgdiff.ps1` で、基準は `render.watercolor 1` (w_on.png)。
  | 条件 | changed | changed>8 | maxAbs | 判定 |
  |------|---------|-----------|--------|------|
  | wobble=0 dry=0 (w_w1, w_plain) | 0% | 0% | 0 | 合格 (一致) |
  | wobble=4 (w_wobble4) | 39.0% | 3.19% | 145 | 合格 (下記) |
  | wobble=16 wobblescale=8 (w_wob16) | 33.5% | 2.37% | 142 | 合格 (下記) |
  | dry=0.5 (w_dry05) | 0.003% | 0.002% | 182 | 不合格 (効果が見えない) |
  | dry=0.6 (w_dry06) | 0.010% | 0.008% | 191 | 平坦部の白点はなし。かすれもごくわずか |
  | dry=1 (w_dry1) | 0.145% | 0.130% | 199 | おおむね合格 (下記) |
- 手ぶれ (合格): 4 倍に拡大した地平線 x≈40〜280 (crop_wob4_horizon.png) と、2 倍の画面下端 (crop_wob4_bottom.png) はなめらかにうねり、前回の縦 5 px の段差とブロック状の段差は見えなかった。
  wobble=16 wobblescale=8 (crop_wob16.png) は細かく波打つが、エッジの二重や鏡像は見えなかった。
- dry=1 (crop_dry1_cube.png、4 倍): 輪郭の暗い線は残り、白いふちには置き換わっていない。線の外側に白い点が点々と付く程度で、平坦部には出ていない。
- 手順 3 (ToonApp の Watercolor チェックボックスと Shadow Tint) はマウス操作が要るので確かめていない。ユーザーに見てもらう。
- 手順 4: AGENTS.md の「Fix 2026-11-24」の行に今回の結果を追記した。
- 起動した ToonApp は pipe に終了コマンドがない (`app.quit` は unknown command) ため、Stop-Process で止めた。

次にやること: dry の曲線を見直す。dry=0.5 でエッジのかすれが目で分かり、dry=1 で今くらい (輪郭の暗化が残る) になるようにする。
例えば、しきい値に dry の平方根を使うか、lerp の下限と上限を上げる案がある (どちらも未検証)。直したら同じ条件で dry=0.5 / 0.6 / 1 を撮り直す。
手ぶれと W1 一致はこの回で合格したので、撮り直さなくてよい。

## 修正 (2026-11-24 自動実行 2回目)

dry の曲線を `Shaders/Effects/PostProcess/Watercolor_PS.hlsl` だけで直した。手ぶれと P1 は触っていない。

- 原因: hDry (細かい紙のノイズと紙の高さの平均) は平均 0.500、標準偏差 0.127 のほぼ正規分布になる。shader と同じ計算を Python で再現し、1264x681・紙のセル 3 px で測った。
  前の規則はしきい値 dry × lerp(0.04, 0.35, edge) を hDry と比べていた。dry=0.5 の完全エッジではしきい値が 0.175 になり、平均から 2.6σ 下なので 0.24% しか抜けない。抜ける割合がしきい値に対して指数的に減るため、スライダーの下半分が効かなかった。
- 新しい規則: hDry をこの正規分布の CDF (tanh 近似) で一様な u に変え、u < dry × 0.127 × edge³ の画素を抜く。抜ける割合は dry に比例する。
  抜けた画素が顔料を 15% 残す点 (`bare * 0.85`) は前と同じ。
- 抜ける割合 (hDry を正規分布と置いた数値積分。画面では数えていない):
  | edge | dry 0.25 | dry 0.5 | dry 0.75 | dry 1 |
  |------|----------|---------|----------|-------|
  | 1    | 3.2%     | 6.3%    | 9.5%     | 12.7% |
  | 0.75 | 1.4%     | 2.7%    | 4.0%     | 5.4%  |
  | 0.5  | 0.4%     | 0.8%    | 1.2%     | 1.6%  |
  画像の再現計算 (前の規則も同じ方法) では、完全エッジで 2.8 / 6.4 / 9.9 / 13.5%。前の規則は dry=0.5 で 0.24%、dry=1 で 12.7% (edge 0.75 で 3.4%、edge 0.5 で 0.46%) だった。
- edge² にすると edge 0.5 で約 2.8% 抜け、中くらいのエッジ (平坦部に近い所) に白点が出るおそれがあるので edge³ にした。dry=1 は前の規則に近く、中くらいのエッジだけやや多い。
- 紙のセル幅 (paper=) で hDry の標準偏差が変わる。同じ Python 再現で測ると、セル 0.5 / 1 / 2 / 3 / 4〜12 px で 0.118 / 0.114 / 0.135 / 0.126 / 0.125〜0.126 だった。完全エッジ・dry 0.5 で抜ける割合は 4.5〜7.5% の幅で動く (数値積分)。0.127 は固定のままにし、shader のコメントに書いた。
- 平均・標準偏差・抜ける割合の上限を名前付きの定数 (kDryHeightMean / kDryHeightSd / kDryMaxBareShare) に分けた。上限が標準偏差と同じ 0.127 なのはたまたまで、意味は別。
- シナリオの検査を新しい式に合わせた。完全エッジで抜ける割合が dry とともに増え、dry=0.5 で 3% 以上、dry=1 で 20% 以下になることも数値積分で確かめる (結果は 3.2 / 6.3 / 9.5 / 12.7%)。
- 確認: シナリオは exit 0 (dxc ps_6_0 -WX を含む 9 項目 OK)。ToonApp の実行と撮影はしていない。
- AGENTS.md の Watercolor W2 に「Dry curve 2026-11-24」の段落を足した。

## 動作確認

1. シナリオ: `python -I .claude/scenarios/20261108-watercolor-w2-toon-hard.py` が終了コード 0 で終わる (dxc でのコンパイル、手ぶれ・ドライブラシの式、dry に対する抜ける割合の増え方を確かめる)。
2. ToonApp Release をビルドし (`Tools/Build/build-app.ps1 -App ToonApp -Configuration Release`、シェーダーは実行時に再コンパイルされる)、前回と同じ条件で撮影する
   (run-wsl.ps1 -Headless、`app.ui hide`、カメラ target 0,1.5,-7.5 yaw 0 pitch 0.15)。`render.watercolor 1` を基準に imgdiff で比べる。
   - `render.watercolor 1 dry=0.5`: エッジにかすれが目で分かる。changed は dry=1 のおよそ半分 (前回の dry=1 が 0.145% なので 0.05〜0.1% 程度の見込み)。
   - `render.watercolor 1 dry=0.6`: 平坦部 (空・床) に白い点がほぼない。
   - `render.watercolor 1 dry=1`: 輪郭の暗化が残り、ところどころ途切れる程度。白いふちには置き換わらない。
   - dry=0.25 / 0.5 / 0.75 / 1 の changed が dry にほぼ比例して増える。
   - `render.watercolor 1 wobble=0 dry=0` が `render.watercolor 1` と一致する (分岐を飛ばすので変わらないはず)。
3. ToonApp の「Toon Shading」タブの Watercolor チェックボックスと Shadow Tint はマウス操作が要るため、ユーザーに目で確かめてもらう (前回から未確認)。
4. 結果を AGENTS.md の Watercolor W2 の「Dry curve 2026-11-24」の段落に追記する (今は "NOT run")。

## 動作確認の結果 (2026-11-24 3回目)

結論は done。手順 1・2・4 は通った。手順 3 (UI) はユーザーに確かめてもらう。

1. シナリオ `python -I .claude/scenarios/20261108-watercolor-w2-toon-hard.py` は終了コード 0 で、9 項目すべて OK だった。完全エッジで抜ける割合は dry 0.25 / 0.5 / 0.75 / 1 で 0.032 / 0.063 / 0.095 / 0.127。
2. `Tools/Build/build-app.ps1 -App ToonApp -Configuration Release` は 4.2 s で成功した。run-wsl.ps1 -Headless で起動し、ログで Watercolor_PS が実行時に再コンパイルされたことを確かめた。`app.ui hide`、`camera.setTarget 0 1.5 -7.5`、`camera.setYawPitch 0 0.15` の条件で撮影した (Build/tmp/verify_w2c/、1264x681)。`render.watercolor 1` との imgdiff は次のとおり。

   | 条件 | changed | changed>8 | maxAbs |
   |------|---------|-----------|--------|
   | `render.watercolor 1` をもう 1 枚 / wobble=0 dry=0 | 0% | 0% | 0 |
   | dry=0.25 | 0.031% | 0.029% | 197 |
   | dry=0.5 | 0.072% | 0.066% | 199 |
   | dry=0.6 | 0.087% | 0.080% | 199 |
   | dry=0.75 | 0.114% | 0.105% | 199 |
   | dry=1 | 0.156% | 0.145% | 199 |

   - changed は dry にほぼ比例し、dry=0.5 は dry=1 の 46% だった (見込みの 0.05〜0.1% に入る)。
   - dry=0.5 では、立方体と球の輪郭に白いかすれが目で分かる (crop_compare.png、3 倍拡大。上から on / dry0.5 / dry1)。
   - dry=0.6 では、RGB 差の合計が 24 を超える画素が 680 あり、空 (y<220) と床 (y 470〜640) には 1 つもなかった。
   - dry=1 では輪郭の暗い線が残り、その外側に白点が増える。白いふちには置き換わらない。
   - wobble=0 dry=0 は `render.watercolor 1` と一致した (0%)。
3. 未確認 (ユーザーに確かめてほしいこと):
   - ToonApp の「Toon Shading」タブにある Watercolor のチェックボックスとパラメータ (wobble、wobble scale、dry など) を動かして、画面が変わること。
   - 同じタブの Shadow Tint の色を変えて、トゥーンの影の色が変わること。
4. AGENTS.md の「Dry curve 2026-11-24」の段落を "run below" に直し、上の数値を追記した。
