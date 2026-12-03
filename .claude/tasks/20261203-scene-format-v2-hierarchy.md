---
title: "シーン形式に親子関係と安定 ID を足し、v1 を読める v2 にする"
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-03
updated: 2026-12-03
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
