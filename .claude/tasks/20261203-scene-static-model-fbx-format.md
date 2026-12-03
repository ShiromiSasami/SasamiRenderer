---
title: "シーンの [static_model] が fbx を gltf として保存・読み込みする"
status: todo
agent: any
model: 
auto: true
priority: 2
created: 2026-12-03
updated: 2026-12-03
source: "20260817-todo220.md の子タスク作成中に発見 (2026-12-03)"
---
## 背景
`Source/Application/ApplicationCoreScene.cpp:246` の SaveScene は `[static_model]` の format を
`Obj ? "obj" : "gltf"` で書くので、FBX のモデルが `format = gltf` で保存される。
読み込み側 (`:373-375`) も `fmt == "obj"` 以外を gltf として扱う。
`[instance]` は `ModelFormatName` (`:127`) と `ParseModelFormat` (`:120`) を使っていて fbx を区別できている。

## やること
`[static_model]` の保存と読み込みを `ModelFormatName` / `ParseModelFormat` に揃える。

## 完了条件
- FBX の static_model を含むシーンを保存すると `format = fbx` になり、読み直すと FBX として読み込まれる。
- obj / gltf の既存シーンが今までどおり読める。
- Debug / Release がビルドできる。
