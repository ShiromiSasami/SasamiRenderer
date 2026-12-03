---
title: 流体 V2 — volumetric / particle ベースの流体力学 (対象と方式の確認待ち)
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-02
updated: 2026-12-02
source: 20260729-todo204.md (流体 V2 残り) から分割。2026-11-08 の回答で着手すると決まった
---

## 背景
FluidApp の水は高さ場 (`FluidHeightfieldSim`) で、砕ける波や飛び散る水は表せない。
親タスク `20260729-todo204.md` で、粒子・体積ベースの流体力学へ進めると決まった。

粒子・体積の手法は、すでに別の場所に部分的にある (2026-12-02 にノートで確認)。
- FLIP 水槽: WaveApp の `FlipWaterSolver` (`Docs/Notes/waveapp.md:23-`)。CPU のみ、64x16x24 で約 8 万粒子、tall cell / quadtree 付き。
- PBF: `Source/Renderer/Fluid/PbfSolver` (`Docs/Notes/cpu-references.md:6`)。GPU 版の前に作った CPU 参照で、`fluid.pbf selftest | run`。
- 粒子からの表面: `PbfIsoSurface` と `GpuIsoSurfaceExtractor` (GPU marching tetrahedra)。
- 飛沫粒子: `20260913-todo091.md` の A5 (Akinci 忠実版) が別に進んでいる。

ゼロから作るより、上のどれかを FluidApp に持ってくるのが近道だが、どれを土台にするかで規模が変わる。

## 判断してほしいこと

### どの方式を土台にしますか
- [ ] WaveApp の FLIP を FluidApp に持ってくる (CPU のまま、まず動かす)
- [ ] PBF を GPU compute にして FluidApp に置く (CPU 参照と照合しながら)
- [x] FLIP を GPU compute で作り直す (最も重い)
- [ ] 今は進めない (A5 の飛沫が終わってから決める)

### 既存の高さ場の水とはどう分けますか
- [ ] 高さ場はそのまま残し、局所的な水槽やシーンとして別に置く
- [x] 高さ場と粒子を組み合わせる (広い水面は高さ場、砕ける所だけ粒子)

## 回答 (2026-12-02 23:36、Work Hub から)

- どの方式を土台にしますか: FLIP を GPU compute で作り直す (最も重い)
- 既存の高さ場の水とはどう分けますか: 高さ場と粒子を組み合わせる (広い水面は高さ場、砕ける所だけ粒子)
