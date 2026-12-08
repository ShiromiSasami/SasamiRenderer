---
title: "シーンの [static_model] が fbx を gltf として保存・読み込みする"
status: done
agent: any
model: 
auto: true
priority: 2
created: 2026-12-03
updated: 2026-12-08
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

## 破棄
着手時に完了済みのため破棄 (2026-12-08)。
- 保存: コミット 0aa4f74 (2026-12-06) で `[static_model]` の format が `ModelFormatName(model->GetModelFormat())` になった (`git show HEAD:Source/Application/ApplicationCoreScene.cpp` の 249 行)。FBX は `"fbx"` で書かれる (同 128-135 行)。
- 読み込み: 同じコミットで `[static_model]` も `ParseModelFormat(ParseString(kv, "format", "gltf"))` を使う (同 382 行)。`"obj"`→Obj、`"fbx"`→Fbx、それ以外→Gltf なので、既存の obj / gltf のシーンは今までどおり読める (同 121-126 行)。
- ビルド: 0aa4f74 の後に f00c2ac などのコミットが積まれている。この破棄の確認ではビルドを流していない。
