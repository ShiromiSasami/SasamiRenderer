---
title: "シーン形式に親子関係と安定 ID を足し、v1 を読める v2 にする"
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-12-03
updated: 2026-12-09
source: "20260817-todo220.md (ゲームエンジン移行) の子タスク (d-1)"
---
親タスク: `20260817-todo220.md`。分割案の 1 番目 (d-1)。ユーザーは d-2 (`20261203-asset-guid-meta.md`) を先に選んだので、auto は false にしてある。d-2 が終わったら auto を true にしてよい。

## 背景
シーンは独自 ini 形式 `# SasamiRenderer Scene v1` で保存する (`Source/Application/ApplicationCoreScene.cpp:188` 以降の SaveScene、`:327` 以降の LoadScene)。
オブジェクトに保存をまたいで変わらない ID が無く、親子関係も無い。

## やること
1. SObject に保存をまたいで変わらない ID を持たせ、シーンに書く。
2. 親子関係 (親の ID) をシーンに書き、読み込みで復元する。ランタイムに親子の Transform 合成が無ければ、それも足す。
3. ヘッダを v2 にし、v1 のファイルは今までどおり読めるようにする。

## 完了条件
- v2 で保存したシーンを読み直すと、ID と親子関係が同じになる。
- 既存の v1 シーンが読める。
- Debug / Release がビルドでき、往復の確認をシナリオで流せる。

## 進捗 (2026-12-09)
- 1〜3 を実装した。`SObject` に `GetId()` / `GetParentId()` を足し、`ApplicationCore` に `FindObjectById` /
  `SetObjectParent` (循環は断る) / `ComputeWorldMatrix` を足した。静的モデルとポイント / スポットライトの位置は
  描画時に親の world を掛ける。シーンのヘッダは v2 で、各オブジェクトの節に `id` / `parent` を書く。v1 は ID を振り直して
  親なしで読む。デバッグコマンド `scene.objects` / `scene.parent` を足した。
- レビューの指摘で直したもの: 親だけが動いたときに子モデルが描き直されない、ID の無い節が後ろの明示 ID を奪う、
  2^62 超の ID で採番が 0 に戻り得る、`21abc` のような ID を 21 と読む、深い親子で再帰がスタックを使い切る。
- 未対応 (Docs/Notes/editor.md の「シーン形式 v2」に記録): エディタの階層表示・Gizmo・ピッキングは親子を見ない、
  Undo / Play スナップショットは親を記録しない、スキンモデル・カメラ・スポットの向きは親に従わない。

## 動作確認
### 往復と v1 互換
PBRApp Release をビルドしたうえで (PBRApp が起動していないこと)、シナリオを流す。
v2 のファイルを読んだときの ID・親・合成後のワールド位置、保存したファイルの `id` / `parent` とヘッダ、保存し直したファイルの再読み込み、
`scene.parent` の循環拒否と親外し、v1 のファイルの読み込みと v2 での保存を確かめ、最後に PASS を出して終了コード 0 になる。
既存の `editor-panels-scene-matrix.py` は待ち関数を `sasami_lib.wait_file` に移したので、あわせて流す。

```verify
powershell -NoProfile -ExecutionPolicy Bypass -File Source/NativeTools/Compile/Build/build-app.ps1 -App PBRApp -Configuration Release
python -I .claude/scenarios/scene-hierarchy-v2.py
python -I .claude/scenarios/editor-panels-scene-matrix.py
powershell -NoProfile -ExecutionPolicy Bypass -File Source/NativeTools/Compile/Build/build-app.ps1 -App PBRApp -Configuration Debug
```

### 親だけを動かしたときの子モデルの描画 (目視)
シナリオでは描画用の行列を読めないので、目で見る。PBRApp を起動し (`run-wsl.ps1 -App PBRApp`)、`editor on` のあと、
ポイントライトとモデルを親子にしたシーンを `scene.load` で読む (シナリオの V2_SCENE の point_light を親、モデルを子にしたもの)。
Details でライトの位置を動かすと、子のモデルが同じだけ同じフレームで動くこと。動かしていないときにモデルが毎フレーム作り直されていないこと
(GPU 時間が親子の無いシーンと変わらない)。

## 動作確認の結果 (2026-12-09)
`verify` の 4 本は Work Hub が流し、すべて終了コード 0 だった。
- `build-app.ps1 -App PBRApp -Configuration Release` → OK (12.5 秒)。
- `scene-hierarchy-v2.py` → PASS (16.5 秒)。v2 の ID・親 (存在しない親 99 は外す)・合成後のワールド位置、保存したファイルの v2 ヘッダと `id` / `parent`、
  保存し直したファイルの再読み込みで同じ値、`scene.parent 20 21` の循環拒否と `scene.parent 21 0` での親外し (子のスポットライトも追従)、
  v1 の 4 オブジェクトが親なし・重ならない非 0 の ID で読めて v2 で保存されること、明示 ID・ID なし・重複・不正な ID の混在で明示 ID が保たれ残りに新しい ID が振られることを確かめた。
- `editor-panels-scene-matrix.py` → PASS (14.7 秒)。`sasami_lib.wait_file` に移した後もパネル開閉と matrix の往復が通る。
- `build-app.ps1 -App PBRApp -Configuration Debug` → OK (12.5 秒)。

完了条件 (往復で ID と親子が同じ、v1 が読める、Debug / Release のビルド、シナリオで往復を流せる) はすべて満たす。
Debug の実行 (デバッグレイヤー) はこのタスクの手順に無く、流していない。

### ユーザーに確かめてほしいこと
- 「親だけを動かしたときの子モデルの描画」の目視。ポイントライトを親、モデルを子にしたシーンを `scene.load` し、Details でライトを動かすと子のモデルが同じフレームで同じだけ動くこと、
  動かしていないときに GPU 時間が親子の無いシーンと変わらないこと。
