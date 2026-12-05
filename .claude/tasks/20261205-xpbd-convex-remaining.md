---
title: "XPBD 凸包剛体の残り (辺どうしの接触・BVH・スリープ・一般凸包の慣性)"
status: todo
agent: any
model: 
auto: true
priority: 2
created: 2026-12-05
updated: 2026-12-05
source: 20260913-todo091 (C0、自前 XpbdSolver を凸包まで広げる) の残り
---

`20260913-todo091.md` の C0 で、`Source/Application/Gameplay/XpbdSolverConvex.cpp` に凸包の剛体を入れた。
入っているのは、地面との接触、凸包どうしの頂点と面の接触 (SAT の面軸)、x 方向のスイープによるブロードフェーズ、接触点での動摩擦、ボックスの形状と慣性まで。
Voronoi 破片 (C1 以降、`20261205-fracture-voronoi.md`) を積むには、次が足りない。

## やること
- 辺どうしの接触: SAT に辺の外積軸を足し、辺と辺の最近点で押し出す (今は頂点が相手の中に入らない交差を見逃す)。
- 凸包と TriangleBvh (シーンの三角形) の接触。カプセルと凸包の接触。
- スリープ: 一定時間ほぼ止まっている剛体を積分から外し、接触で起こす。
- 一般凸包の慣性: 点群から凸包を作る (quickhull など)、体積・重心・慣性テンソルを求め、重心へ移して主軸に回す (今の `AddHull` は頂点が重心まわり・主軸に揃っている前提)。
- 各項目に selftest を足す (`RunXpbdConvexSelfTest`)。

## 完了条件
- `gameplay.xpbd selftest` が全件通り、上の各項目に 1 件以上の check がある。
- `.claude/scenarios/20261125-xpbd-solver.py` が通る。
