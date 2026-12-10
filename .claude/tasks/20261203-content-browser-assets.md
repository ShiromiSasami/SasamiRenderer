---
title: "Content Browser でテクスチャ・マテリアルも扱い、検索を付ける"
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-03
updated: 2026-12-03
source: "20260817-todo220.md (ゲームエンジン移行) の子タスク (a-2)"
---
親タスク: `20260817-todo220.md`。分割案の 4 番目 (a-2)。アセットの GUID と `.meta` (`20261203-asset-guid-meta.md`) を待つので blocked にしてある。

## 背景
Content Browser はモデルの配置専用で、テクスチャやマテリアル、検索、サムネイルが無い (`Source/Application/Editor/ContentBrowserPanel.cpp`)。

## やること
1. GUID の索引を使って、モデルに加えてテクスチャ・マテリアルを一覧する。
2. 名前での検索 (絞り込み) を付ける。
3. サムネイルは必須にしない。入れる場合は手順と負荷を本文に書く。

## 完了条件
- Content Browser でモデル・テクスチャ・マテリアルが種類別に見え、検索で絞り込める。
- 既存のモデル配置の操作が今までどおり使える。
- Debug / Release がビルドできる。

2026-12-10 blocked → todo: 待っていた 20261203-asset-guid-meta.md が done (20261208-blocked-to-hold)。
