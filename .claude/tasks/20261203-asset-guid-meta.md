---
title: "アセットに GUID と .meta (インポート設定) を付け、シーンから GUID で参照する"
status: todo
agent: any
model: 
auto: true
priority: 2
created: 2026-12-03
updated: 2026-12-03
source: "20260817-todo220.md (ゲームエンジン移行) の子タスク (d-2)。2026-12-03 ユーザー回答で最初に進めると決定"
---
親タスク: `20260817-todo220.md`。分割案の 3 番目 (d-2) で、ユーザーが最初に進めるものに選んだ。

## 背景
シーンはモデルをパス文字列で参照する (`ApplicationCoreScene.cpp:248,265`)。ファイルを動かすとシーンが壊れ、
インポート設定 (スケール、形式など) はシーン側の `[static_model]` / `[instance]` に毎回書いている。
メッシュにはバイナリ変換キャッシュ (`Source/Application/Loader/StaticMeshCache.cpp`) があるが、テクスチャのキャッシュ、
インポート設定、`.meta` は無い。

## やること
1. `Assets/` 以下のアセット (まずモデル: obj / fbx / gltf / glb) に、隣に `<file>.meta` を置く仕組みを作る。
   中身は ini 形式 (`IniDocument` を使う、`Docs/Notes/shared-helpers.md`) で、`guid` と、モデルのインポート設定 (format、uniform_scale など今シーンに書いている値) を持つ。
2. `.meta` が無いアセットは、読み込み時かエディタの操作で GUID を発行して `.meta` を書く。GUID の作り方は `CoCreateGuid` などの標準機能を使う。
3. GUID からパスを引く索引 (起動時に `Assets/` を走査して `.meta` を読む) を作る。
4. シーン保存で `path` に加えて `guid` を書き、読み込みでは `guid` を優先し、引けなければ `path` に戻す。古いシーン (guid なし) はそのまま読めること。
5. テクスチャの変換キャッシュはこのタスクに含めない (必要なら別タスク)。

## 完了条件
- モデルを読み込むと隣に `.meta` ができ、2 回目以降は同じ GUID が使われる。
- 保存したシーンに `guid` が入り、モデルのファイルを別フォルダへ動かして (`.meta` も一緒に) もシーンが読める。
- guid の無い既存シーン (`Assets/` 内の既存 `.scene` など) が今までどおり読める。
- Debug / Release の PBRApp がビルドでき、上の確認をシナリオ (`.claude/scenarios/`) で流せる。

## メモ
- シーン形式の版上げ (親子と安定 ID、d-1: `20261203-scene-format-v2-hierarchy.md`) と同じ場所を触る。guid の追加は v1 のまま key を足すだけにし、版上げは d-1 に任せる。
- `.meta` を Git に含めるかどうか (Unity と同じく含める想定) は、着手時に決めて本文に書く。
