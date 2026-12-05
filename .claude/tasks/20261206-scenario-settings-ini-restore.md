---
title: "シナリオが PBRApp.settings.ini を書き換えたまま終わる"
status: todo
agent: any
model: 
auto: true
priority: 2
created: 2026-12-06
updated: 2026-12-06
source: "2026-12-06 20261022-todo055 の調査で発見"
---

## 背景

PBRApp は終了時に、そのときの設定を `PBRApp.settings.ini` (リポジトリ直下、git 管理外) に保存する。
シナリオが pipe で設定を変えると、その値がユーザーの ini に残る。

- `.claude/scenarios/pso-rhi-postprocess.py` (83 行、103 行) と `lensflare-raytraced-launch.py` (76 行) は `render.exposure 1` を送る。
  12/03 以降、PBRApp の露出が 1 になり回廊が約半分の明るさになったのはこれが原因と見ている (20261022-todo055)。
- todo055 の調査でも、`render.gbuffer Albedo` と `render.gi on` を送ったあとに閉じると、ini に `gBufferDebugView = 1` と `[gi] baked = 1` が残った。
- `bistro-split-identity.py` は起動前に ini と `PBRApp.scene` を退避して終わりに戻している (`SESSION_FILES`、154〜190 行)。ほかのシナリオにはこの処理が無い。

## やること

- `sasami_lib.launch` / `lib.close` の周りか共通の仕組みで、起動前に ini (と必要なら `PBRApp.scene`) を退避し、終了後に戻す。
  `bistro-split-identity.py` の処理を共通部品に移して両方から使う。
- PBRApp 以外のアプリ (`<App>.settings.ini`) も同じ問題がないかを確かめる。

## 完了条件

- 既存の PBRApp シナリオ (例 `pso-rhi-postprocess.py`) を流す前後で `PBRApp.settings.ini` の中身が変わらない。
- 自己確認のシナリオで、設定を変えて閉じても ini が戻ることを判定する。
