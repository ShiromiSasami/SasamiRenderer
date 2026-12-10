---
title: C# スクリプトコンポーネントとホットリロード (スクリプティング第 2 段階)
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-12-06
updated: 2026-12-09
source: 20260922-todo221 の最小段階の後続 (2026-12-06 回答の選択肢 2 と 3)
---

20260922-todo221 で ScriptApp に C# の最小段階 (hostfxr 起動、C# 関数呼び出し、C# からのログ、`script.selftest`) を入れた。
仕組みは `Docs/Notes/scripting-csharp.md`。

## やること

- オブジェクトに付けるスクリプトコンポーネント (OnStart / OnUpdate) と Transform の読み書き。
- ホットリロード (AssemblyLoadContext の破棄と再読み込み)。
- C# 側の例外を `[UnmanagedCallersOnly]` の境界で捕まえて C++ にエラーとして返す。

## 着手前に確かめること

- どこまでを 1 回で作るか、ScriptApp 以外に広げるかはユーザーに確認する。

## 完了条件

- スクリプトコンポーネントの OnUpdate が Transform を動かすことを debug コマンドで確かめられる。

## 統合
2026-12-09 に `20261209-merge-scripting.md` の段 1 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
