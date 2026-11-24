---
title: XPBD ソルバ（粒子、距離制約、関節の角度制限、静的メッシュとの衝突）
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-11-25
updated: 2026-11-25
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
