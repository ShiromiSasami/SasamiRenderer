---
title: "sky アンビエントに空の可視性を掛ける (設計から)"
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-12-04
updated: 2026-12-10
source: "20260827-todo180 の回答 (2026-12-04 Work Hub)"
---

## 方式の選択 (2026-12-05 に回答済み)

### 方式の選択
空の可視性をどこから取るか。どれも未調査で、計画 (下の「やること」) を見てから選んでもらう。
- [x] GI プローブの可視性 (ミスしたレイの割合をプローブに持たせる)
- [ ] GTAO + bent normal (画面空間なので屋根のような遠い遮蔽は取れない)
- [ ] 高さマップ / ボクセル占有で上方向の遮蔽を引く

前提の Chebyshev 可視性 (`20261108-gi-probe-visibility-chebyshev`) は済み。

## 背景
GI オフ (IBL 0) のとき、間接光は sky アンビエントになる。ディフューズは `EvaluateDiffuseIrradianceFromSh`、
スペキュラは `EvaluateSkyAmbientSpecular` (`Shaders/Raster/Lighting/PBR/PBR_IBL.hlsli:52-60`、行番号は要再確認) で、どちらも空と地面の
半球を投影した SH をそのまま使い、空の遮蔽を持たない。掛かる遮蔽は specularOcclusion (ao² × horizon、
`Shaders/Raster/Lighting/PBR/PBR_BRDF.hlsli:286-290`、行番号は要再確認) だけで、これは画面空間の近距離の AO に由来する。

20260827-todo180 で、Sponza のアーケードの屋根の下にある鉢植えの葉が、GI オフのときだけ白っぽく光ることを確かめた。
葉のアルベドは R / B がほぼ 0 なので、F0 4% の空の映り込みが R / B でディフューズより大きくなる。
既定の GI モードでは葉に環境スペキュラは乗らない (数値と画像は todo180 の「on/off 比較の結果」、
`Build/keep/todo180_leaf_envspec/`、確認用シナリオ `.claude/scenarios/leaf-environment-specular.py`)。
`render.skyambient spec=0` にすると葉は戻るが、金属の吊り具やランプが黒くなる (Docs/Notes/gi-and-indirect.md SA-2)。

## やること
- 空の可視性をどこから取るかを設計する。候補は次のとおりで、どれも未調査。
  - GI プローブの可視性: プローブには Chebyshev 用の距離マップがある (20261108-gi-probe-visibility-chebyshev)。
    ミスしたレイの割合 (空の見える割合) をプローブごとに持たせ、GI オフでも読めるようにできるか。
    ただし GI オフはプローブが無い場面も含むので、無いときの扱いも決める。
  - ベントノーマルと可視コーン: GTAO + bent normal (20261030-todo045 の P8) で、SH を引く向きと
    スペキュラ遮蔽 (Jimenez 2016 の cone-cone 交差) を求める。画面空間なので屋根のような遠い遮蔽は取れない。
  - そのほか: 高さマップやボクセル占有 (Docs/Notes/voxel-occupancy-sdf.md) で上方向の遮蔽を引く。
- AGENTS.md の「Evidence-Based Implementation」に沿って、先行事例 (DDGI、UE の sky light occlusion / distance field AO、
  GTAO の specular occlusion など) から何が使えるかと不明点を短い計画にまとめ、ユーザーに方式を選んでもらう。
- 実装は方式が決まってからにする。マルチバックエンド (DX12 / DX11 / Vulkan / OpenGL) で動くかも計画に書く。

## 完了条件
- 方式の候補ごとに、遮蔽が取れる範囲、コスト、バックエンドの対応を比べた計画が本文にあり、ユーザーが方式を選んでいる。
- (実装まで進む場合) GI オフの PBRApp で、todo180 と同じ葉の視点で葉の IndirectSpecular が下がり、
  Sponza 全景で金属の吊り具やランプが黒く戻らないことを on/off の画像差分で示す。

## 回答 (2026-12-05 12:15、Work Hub から)

- 方式の選択: GI プローブの可視性 (ミスしたレイの割合をプローブに持たせる)

## 方式の比較 (2026-12-09 に記録。選択は上の回答)

| 方式 | 遮蔽が取れる範囲 | コスト | バックエンド |
|------|------|------|------|
| GI プローブの可視性 (採用) | プローブ間隔より大きい遮蔽 (屋根、回廊、中庭の壁)。プローブ間隔より細かい形は取れない | 焼き込み時に radiance レイ 64 本のミスを L1 SH に足すだけ。描画時は 8 コーナーの読み出し (照度と同じ重み) | 焼き込みは DXR なので DX12 のみ (プローブ GI 全体の負債と同じ)。他のバックエンドは焼き込み済みデータを読む経路が無く、可視性 1 のまま |
| GTAO + bent normal | 画面内の近距離だけ。屋根のように画面外や遠い遮蔽は取れない | 画面解像度に比例 (AO パスの追加分) | 画面空間なので 4 バックエンドに移しやすい。todo045 P8 が前提 |
| 高さマップ / ボクセル占有 | 上方向の遠い遮蔽。高さマップは張り出し (アーケードの屋根の下) を表せない。ボクセルは解像度次第 | ボクセル化とコーントレース 1 本程度 | 占有の生成が DX12 の compute のみ (voxel-occupancy-sdf.md)。移植が要る |

先行事例: DDGI (Majercik 2019、RTXGI) はプローブのレイで照度と距離を持つので、同じレイからミスを数えれば追加のレイは要らない。UE の Sky Light は Distance Field AO の bent normal と可視コーンで空を遮蔽し、暗くなりすぎる対策に `Min Occlusion` と `Occlusion Tint` を持つ。不明点だった「プローブが無いとき」は可視性 1 (遮蔽しない) にした。

## 実装 (2026-12-09)
- 焼き込み: `GI_ProbeUpdate_CS.hlsl` が radiance レイのミスを L1 SH (4 係数) に射影し、SH 係数 4..7 の .w に照度と同じ EMA で書く。プローブキャッシュ v11。
- 描画: GI オフ (sky アンビエント) のとき、`GI_SampleProbeSkyVisibility` (`GI_Common.hlsli`) が拡散向きとスペキュラ向きの可視性を返し、Deferred / CookTorranceGGX が sky アンビエントの拡散、スペキュラ、クリアコートに掛ける。焼き込みが無いとき (GI CB の probeDataValid) とプローブが無い画素は 1。
- 切り替え: `render.skyambient vis=0|1` (既定 1、LightCB lightCounts[3] の bit 1024)。
- 結果 (PBRApp Release、画像は `Build/keep/sky_ambient_vis/`): 葉の IndirectSpecular (sRGB) は (31.9, 29.1, 22.5) から (1.1, 0.9, 0.6) に下がった。屋根の上の IndirectIrradiance は平均 130.6 から 112.5 で、ほぼ残る。
- 満たせていない完了条件: Sponza の回廊 (カメラ -9,2.5,0) の金属は FinalLit 平均 55.2 から 2.7 に、画面全体も 58.8 から 4.1 に落ち、吊り具やランプは黒く戻る。実装の誤りではなく、GI オフには跳ね返りの光が無いので、空がほとんど見えない回廊と中庭の下側が黒くなる (中庭の床から見上げた IndirectIrradiance でも、上の方の壁だけが残る)。葉の FinalLit も (37, 60, 25) から (2, 3.5, 0.9) とほぼ黒になる。
- 未確認: Debug ビルドとデバッグレイヤー、CinemaApp などほかのアプリ。

## 実装 (2026-12-10): 可視性の下限
- 回答に従い、Deferred / CookTorranceGGX で可視性を `lerp(min, 1, vis)` にした。min は `render.skyambient min=0..1` (既定 0.3、`RenderSettings::skyAmbientProbeVisibilityMin`、LightCB `runtimeAoParams.y`)。拡散・スペキュラ・クリアコートのすべてに同じ下限が掛かる。
- シナリオ `sky-ambient-probe-visibility.py` に min=0 と min=0.3 の全景の比較を足し、金属の判定を入れた (min=0.3 が min=0 より明るく、vis=0 の 25% 以上残る)。25% は sRGB の平均値で、下限 0.3 の線形値から見積もった値で、実測していない。
- 確認済み: 2 つのシェーダーの DXC コンパイル (ps_6_6)、シナリオの構文。未確認: C++ のビルド、実行、数値、Debug ビルド。

## 動作確認

### 段 1: プローブの空の可視性 / 段 2: 可視性の下限 (min)
```verify
powershell -NoProfile -ExecutionPolicy Bypass -File Source/NativeTools/Compile/Build/build-app.ps1 -App PBRApp -Configuration Release
python .claude/scenarios/sky-ambient-probe-visibility.py
```
期待する結果: ビルドが通り、シナリオの最後の行が PASS (PBRApp Release を起動して閉じる。キャッシュが古ければ再ベイクで 1 分ほど掛かる)。葉の IndirectSpecular が vis=1 (min=0.3) で 10% 以上下がり、屋根の上は 75% 以上残る。全景の金属 FinalLit は min=0.3 で min=0 より明るく、vis=0 の 25% 以上残る。`-- overview:` の行の 3 つの値と、`-- leaves:` の値を本文とノート (Docs/Notes/gi-and-indirect.md SA-4b) に記録する。

目視: `python .claude/scenarios/sky-ambient-probe-visibility.py --keep Build/tmp/skyvis` で残る `overview_final_vis0.png`、`overview_final_vis1_min0.png`、`overview_final_vis1.png` を見比べ、min=0.3 で回廊の金属の吊り具やランプが黒くならず、葉 (`leaf_final_vis1.png`) が白っぽく光っていないことを確かめる。

## 判断してほしいこと

### GI オフで空の可視性を掛けると回廊や金属がほぼ黒になります。どう扱いますか
- [x] UE の Min Occlusion と同じ下限を足す (可視性を lerp(下限, 1, vis) にする。既定 0.3 程度で始め、`render.skyambient min=` で変えられるようにする)
- [ ] スペキュラだけに掛け、拡散には掛けない (葉の光沢は消えるが、金属は拡散を持たないので黒いまま)
- [ ] 既定を vis=0 にして、可視性は選んだときだけ掛ける (今の見た目を保つ)
- [ ] 今は進めない (このまま vis=1 を既定で残す)

## 回答 (2026-12-09 20:20、Work Hub から)

- GI オフで空の可視性を掛けると回廊や金属がほぼ黒になります。どう扱いますか: UE の Min Occlusion と同じ下限を足す (可視性を lerp(下限, 1, vis) にする。既定 0.3 程度で始め、`render.skyambient min=` で変えられるようにする)

## 動作確認の結果 (2026-12-10)
- `build-app.ps1 -App PBRApp -Configuration Release`: 終了コード 0 (Work Hub が流した、101 秒)。
- `python .claude/scenarios/sky-ambient-probe-visibility.py`: PASS (Work Hub、33 秒)。`--keep Build/tmp/skyvis` でもう一度流して PASS、数値も同じだった。close の後に読み取りスレッドの UnicodeDecodeError (0x8f) が出るが、既知の現象で判定には影響しない。
- `-- leaves:` IndirectSpecular vis0 (31.9, 29.1, 22.5) → vis1 (9.9, 8.9, 6.6) で約 69% 下がる。FinalLit は (37.4, 60.3, 25.1) → (12.8, 23.4, 7.7)。
- `-- overview:` 金属 FinalLit vis0 55.2 / vis1 min0 2.7 / vis1 min0.3 22.4 (vis0 の 41%)。画面全体は 58.9 / 4.1 / 24.2。
- 屋根の上の IndirectIrradiance は 130.6 → 121.9 (93% 残る)。
- 目視: overview_final_vis1.png (min=0.3) は vis0 より暗いが、左の吊りランプと右の柱の金具の形は見える。leaf_final_vis1.png の葉は緑で、白っぽい光りは無い。
- 数値はノート Docs/Notes/gi-and-indirect.md の SA-4b にも書いた。
- 未確認: Debug ビルドとデバッグレイヤー、ほかのアプリ、DX12 以外のバックエンド (焼き込みが DX12 のみで可視性 1 のまま)。
- ユーザーに確かめてほしいこと: 下限 0.3 の暗さで回廊の見た目がよいか (`Build/tmp/skyvis/overview_final_vis0.png` と `overview_final_vis1.png` を並べて見る)。
