---
title: "群衆の遠距離 LOD をインポスター (カメラ向きの板) にする"
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-12-05
updated: 2026-12-09
source: "20260904-todo106.md (群衆) の子タスク。2026-12-05 Work Hub の回答で、残り 4 項目のうち最初に進めると決まった"
---
## 背景
親タスク `20260904-todo106.md` (10 万体の群衆) の残り項目の 1 つ。今の群衆は `CrowdCull_CS` が距離で LOD0〜2 を選び、
LOD ごとに `DrawIndexedIndirect` で VAT メッシュを描く (`Docs/Notes/crowd.md`)。最も遠い LOD2 も 342 インデックスのメッシュなので、
画面上で数ピクセルの遠方の個体を板 1 枚 (2 三角形) に置き換えて頂点処理を減らす。

## 先行事例 (AGENTS.md の Evidence-Based Implementation に沿った計画の材料)
- Tecchia, Loscos, Chrysanthou "Image-Based Crowd Rendering" (IEEE CG&A 2002): 群衆の各個体を、視点方向 x アニメーションフレームごとに焼いた画像の板で描く。
- Dobbyn ほか "Geopostors" (I3D 2005): 近くはメッシュ、遠くはインポスターに切り替える群衆の混成 LOD。
- Ryan Brucks "Octahedral Impostors" (UE4 Impostor Baker, 2018): 方向をオクタヘドラル / 半オクタヘドラルの格子で割り当て、隣の方向の画像を混ぜる。
  アルベドと法線 (と深度) を焼き、遅延シェーディングで照らす。
- 当てはまること: 遅延描画なので、アルベドと法線を焼いて GBuffer に書けば、メッシュの個体と同じライトで照らせる。
- 分からないこと (推測): Fox の焼き込みに要る方向数・姿勢数・タイル解像度と、LOD2 との切り替え距離で見た目の飛びが目立つか。実測して決める。

## やること (案。着手時に計画として見直す)
1. 焼き込み: クリップごとに、方位 N 方向 (初版は水平 8 方向、見下ろしは後回し) x 姿勢 M フレーム (VAT のフレームを間引く) を、
   正射影で `CrowdVat_VS` を使ってアトラスに描く。出力はアルベド (RGBA8、α でマスク) と法線 (RGBA8 か RG16)。DX12 のみ (群衆経路と同じ負債)。
2. カリング: `CROWD_MAX_LODS` を 4 にし、`CrowdCull_CS` に「lodDistance3 以上はインポスター」を足す (`CrowdGpuCuller.h:17` の距離配列も 1 つ増やす)。
   インポスターの引数は indexCount=6 の別レコードにするか、DrawInstanced を使う。
3. 描画: `CrowdImpostor_VS/PS` を新しく作る。VS は `g_visible` のインポスター区間を読み、エージェントの位置・向き・animTime から
   方向タイルと姿勢タイルを選び、カメラに向いた板を出す。PS はアルベドと法線をサンプルして GBuffer に書き、α でクリップする。
4. 影: 初版はインポスターを影に入れない (`DrawShadowDepth` は LOD2 までのまま) か、板を影にも描くかを決めて書く。
5. 切り替え: `crowd.lod` にインポスター距離を足し、`crowd.lod force 3` でインポスターだけを見られるようにする。オン/オフの切り替えを付ける。

## 完了条件
- CrowdApp でインポスターのオン/オフと距離を変えられ、遠距離の個体が板で描かれる。
- オン/オフの画像差分 (同じカメラで撮った PNG 2 枚) を撮り、遠方の見た目を確かめている。
- 10 万体 (PerfLab `crowd_cull` か CrowdApp) で、インポスター有無の GPU 時間を比べた数値を `Docs/Notes/crowd.md` に書いている。
- Debug / Release がビルドでき、Debug でデバッグレイヤーの新しいエラーが出ない。

## メモ
- 方向の格子をオクタヘドラルにするか水平方向だけにするかは、CrowdApp のカメラの高さで決める (高所から見下ろすなら半オクタヘドラル)。

## 統合
2026-12-09 に `20261209-merge-crowd-rest.md` の段 2 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
