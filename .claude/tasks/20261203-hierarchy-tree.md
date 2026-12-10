---
title: "エディタのヒエラルキーを親子ツリーにし、リネームとドラッグでの親付け替えを入れる"
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-03
updated: 2026-12-03
source: "20260817-todo220.md (ゲームエンジン移行) の子タスク (a-1)"
---
親タスク: `20260817-todo220.md`。分割案の 2 番目 (a-1)。親子関係を持つシーン形式 (`20261203-scene-format-v2-hierarchy.md`) を待つので blocked にしてある。

## 背景
ヒエラルキーは Lights / Models / Cameras の固定 3 グループのフラット一覧 (`Source/Application/Editor/SceneHierarchyPanel.cpp:176-200`)。

## やること
1. 親子関係に沿ったツリー表示にする。
2. オブジェクトのリネームを入れる。
3. ドラッグ&ドロップで親を付け替え、Undo/Redo に載せる。

## 完了条件
- 親子を持つシーンを開くとツリーで表示され、ドラッグで付け替えた結果が保存・再読み込み後も残る。
- 付け替えとリネームが Undo/Redo できる。
- Debug / Release がビルドできる。

2026-12-10 blocked → todo: 待っていた 20261203-scene-format-v2-hierarchy.md が done (20261208-blocked-to-hold)。
