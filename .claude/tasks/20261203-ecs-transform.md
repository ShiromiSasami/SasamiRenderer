---
title: "ECS: Transform を ECS 側に持たせ、SObject との二重管理を減らす"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-03
updated: 2026-12-03
source: "20260817-todo220.md (ゲームエンジン移行) の子タスク (b-1)"
---
親タスク: `20260817-todo220.md`。分割案の 5 番目 (b-1)。親タスクの「着手順の注意」により、ECS は (a)(d) の後に進める。
影響範囲が広いので auto は false にしてある。

## 背景
`Source/Application/ECS/EcsRegistry.h` を使っているのは `ApplicationCore.h` と `ApplicationObjectManagement.cpp` だけで、
SObject を種別ごとに列挙する索引にとどまる。データは SObject と Component が持ち、二重管理になっている。
群衆 (todo014) が ECS の最初の適用先と決まっている。

## やること
1. 群衆 (CrowdApp、`Docs/Notes/crowd.md`) の設計と合わせて、Transform を ECS の Component として持たせる方針を決め、本文に書く。
2. SObject の Transform を ECS 側へ移し、SObject からはそれを参照する形にする。

## 完了条件
- Transform の正しい値が 1 か所 (ECS) にだけあり、エディタのギズモ・シーン保存・描画が今までどおり動く。
- CrowdApp と PBRApp の Debug / Release がビルドでき、表示が変わらないこと (画像比較) を確かめている。
