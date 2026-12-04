---
title: "sky アンビエントに空の可視性を掛ける (設計から)"
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-04
updated: 2026-12-04
source: "20260827-todo180 の回答 (2026-12-04 Work Hub)"
---

## 背景
GI オフ (IBL 0) のとき、間接光は sky アンビエントになる。ディフューズは `EvaluateDiffuseIrradianceFromSh`、
スペキュラは `EvaluateSkyAmbientSpecular` (`Shaders/Raster/Lighting/PBR/PBR_IBL.hlsli:52-60`) で、どちらも空と地面の
半球を投影した SH をそのまま使い、空の遮蔽を持たない。掛かる遮蔽は specularOcclusion (ao² × horizon、
`Shaders/Raster/Lighting/PBR/PBR_BRDF.hlsli:286-290`) だけで、これは画面空間の近距離の AO に由来する。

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
