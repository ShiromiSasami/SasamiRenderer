---
title: XPBD の剛体と関節の角度制限（コーン + ねじれ）
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-11-28
updated: 2026-11-28
source: 20261125-xpbd-solver から分割 (2026-11-28)
---

`20261125-xpbd-solver.md` の「やること」3。ユーザーの回答 (2026-11-27) で、関節の向きは剛体で持たせる
（Müller ほか 2020 "Detailed Rigid Body Simulation with Extended Position Based Dynamics"）と決まっている。

## やること

1. `Source/AppFramework/Gameplay/XpbdSolver` に剛体（位置、向き、慣性、前の状態）を足し、サブステップで
   粒子と同じ順に予測、制約、速度の更新をする（論文の Algorithm 2）。
2. 位置の関節（2 物体の取り付け点を一致させる）と、角度の制限（コーンのスイング角、ねじれ角）。
3. 地面と TriangleBvh との衝突を剛体にも広げる（取り付け点ではなく形状が要る。カプセルが候補）。
4. selftest（制限角を超えないこと、振り子の周期）と `gameplay.xpbd` へのコマンド追加、シナリオ。

## メモ

- 粒子の XPBD は `20261125-xpbd-solver` で実装済み（`gameplay.xpbd`、シナリオ `.claude/scenarios/20261125-xpbd-solver.py`）。
- ラグドール（`20261125-ragdoll.md`）はこの上に作る。
