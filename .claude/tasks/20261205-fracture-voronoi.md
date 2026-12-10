---
title: "破壊表現 C1〜C4 (Voronoi 事前破砕・破片の剛体・インスタンス描画・粉塵)"
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-05
updated: 2026-12-05
source: 20260913-todo091 の C1〜C4 を分けた
---

`20260913-todo091.md` (流体: A5 飛沫と C 破壊の残件) の C のうち、C0 (剛体の土台) より後の項目。
剛体は 3 本立てにする (2026-12-05 回答)。自前の XpbdSolver (`20261205-xpbd-convex-remaining.md`)、
Jolt Physics (`20261205-jolt-physics.md`)、PhysX 5 (`20261205-physx5.md`) の 3 つ。

## やること
- C1 事前破砕 (Voronoi fracture) のアセット生成。破片は凸包として、剛体の形状に渡せる形で出す。
- C2 破片の剛体シミュレーション。3 つの剛体のどれで動かすかを切り替えられるようにし、同じ場面で比べる。
- C3 破片のインスタンス描画 (1 オブジェクト = 1 ドローでは数に上限がある。仮想ジオメトリ側の知見と重なる)。
- C4 粉塵 (B の煙 `SmokeVolumeSim` と共有できる)。

## 前提
blocked: 少なくとも 1 つの剛体で凸包の破片を積めるようになるまで待つ (`20261205-xpbd-convex-remaining.md` の一般凸包の慣性、または Jolt の導入)。

2026-12-10 blocked → todo: 20261205-xpbd-convex-remaining.md・jolt-physics・physx5 がすべて done (20261208-blocked-to-hold)。
