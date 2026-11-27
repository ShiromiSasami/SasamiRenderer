---
title: XPBD ソルバ（粒子、距離制約、関節の角度制限、静的メッシュとの衝突）
status: waiting
agent: any
model: 
auto: false
priority: 2
created: 2026-11-25
updated: 2026-11-27
source: 20261123-ragdoll-pbd-capsule-controller から分割 (2026-11-25)
---

親タスク: `20261123-ragdoll-pbd-capsule-controller.md` の「やること」2 を切り出した。
親タスクではカプセルコントローラ（1）と selftest / デバッグコマンド（4）だけを実装した。

## 参考

- Müller, Heidelberger, Hennix, Ratcliff, "Position Based Dynamics", 2007
- Macklin, Müller, Chentanez, "XPBD: Position-Based Simulation of Compliant Constrained Dynamics", 2016
- Müller ほか, "Detailed Rigid Body Simulation with Extended Position Based Dynamics", 2020（関節の角度制限）

## やること（案、着手前に計画を詰める）

1. 粒子（位置、前位置、逆質量）と XPBD のサブステップ（予測、制約の反復、速度の更新）。
2. 距離制約（コンプライアンス付き）。
3. 関節の角度制限（コーン + ねじれ）。剛体の向きを持たせるか、粒子 3 点で向きを表すかを決める。
4. 地面と静的メッシュとの衝突。`AppFramework/Gameplay/TriangleBvh`（親タスクで追加した CPU BVH）を使える。
5. selftest（振り子の周期、距離の保存、角度制限が守られること）とデバッグコマンド。

## メモ

- ラグドール（`20261125-ragdoll.md`）はこのソルバの上に作る。
- 2026-11-27 自動実行: 着手前に止めた。コードは何も変えていない。置き場所の見当は `Source/AppFramework/Gameplay/`
  （`TriangleBvh` と `CapsuleCharacterController` と同じ所）で、selftest は `RunCapsuleSelfTest` に倣い、
  コマンドは `gameplay.capsule` と同じ `DebugAnimCommands.cpp` に `gameplay.xpbd` として足す。
  確認は `.claude/scenarios/20261123-ragdoll-pbd-capsule-controller.py` と同じく、CrowdApp Release を起動して行う。

## 判断してほしいこと

### 関節の向きはどう持たせますか
- [ ] 剛体で持たせる（Müller 2020。各ボーンが位置、向き、慣性を持つ。コーンとねじれの制限を直接書け、ラグドールにもそのまま使える。実装は多い）
- [ ] 粒子 3 点で表す（Müller 2007 の延長。距離制約だけで形を保ち、角度制限は粒子の位置から近似する。実装は少ないが、ねじれの制限は粗くなる）
- [ ] 今は進めない（ラグドールの要件が固まってから決める）

### 1 回の作業でどこまで進めますか
- [ ] 1〜5 をまとめて実装する
- [ ] 先に 1、2、4、5 を作り（粒子、距離制約、衝突、selftest）、関節の角度制限 3 は別のタスクに分ける
- [ ] 今は進めない
