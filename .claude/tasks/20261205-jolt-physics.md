---
title: "Jolt Physics を Libraries/ に入れて剛体の 1 本にする"
status: done
agent: any
model: 
auto: true
priority: 2
created: 2026-12-05
updated: 2026-12-09
source: 20260913-todo091 の回答 (2026-12-05 15:44)「２つともライブラリをいれ、自前も実装」
---

破壊表現 (C) の剛体を、自前の XpbdSolver に加えて外部ライブラリでも動かす。回答の「２つとも」は、
選択肢にあった 2 つのライブラリ (Jolt Physics と PhysX 5) と読んだ。PhysX 側は `20261205-physx5.md`。

## やること
- Jolt Physics の最新リリースを取得し、版とライセンス (MIT の想定) をリポジトリで確かめる。`Libraries/JoltPhysics/` に置く。
- 静的ライブラリとしてビルドに載せる (C++17 以上、v145 ツールセット、Debug / Release の各構成)。`Libraries\` は PCH を使わない。
- 最小の接続: 箱を地面に落として積む selftest コマンド (例 `gameplay.jolt selftest`) を CrowdApp で動かす。
- `Docs/Notes/` に版、ビルド手順、決定論モードの有無を書く。

## 完了条件
- x64 Debug / Release がビルドでき、selftest が通る。

## 統合
2026-12-09 に `20261209-merge-physics-engine.md` の段 1 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
