---
title: XPBD ソルバ（粒子、距離制約、関節の角度制限、静的メッシュとの衝突）
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-11-25
updated: 2026-12-01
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
- [x] 剛体で持たせる（Müller 2020。各ボーンが位置、向き、慣性を持つ。コーンとねじれの制限を直接書け、ラグドールにもそのまま使える。実装は多い）
- [ ] 粒子 3 点で表す（Müller 2007 の延長。距離制約だけで形を保ち、角度制限は粒子の位置から近似する。実装は少ないが、ねじれの制限は粗くなる）
- [ ] 今は進めない（ラグドールの要件が固まってから決める）

### 1 回の作業でどこまで進めますか
- [ ] 1〜5 をまとめて実装する
- [x] 先に 1、2、4、5 を作り（粒子、距離制約、衝突、selftest）、関節の角度制限 3 は別のタスクに分ける
- [ ] 今は進めない

## 回答 (2026-11-27 20:14、Work Hub から)

- 関節の向きはどう持たせますか: 剛体で持たせる（Müller 2020。各ボーンが位置、向き、慣性を持つ。コーンとねじれの制限を直接書け、ラグドールにもそのまま使える。実装は多い）
- 1 回の作業でどこまで進めますか: 先に 1、2、4、5 を作り（粒子、距離制約、衝突、selftest）、関節の角度制限 3 は別のタスクに分ける

## 自動実行メモ (2026-11-27 20:41)

Work Hub の自動実行 (セッション 10a049aa52be、完了) が終わりましたが、status が doing のままだったので waiting に戻しました。結果は Work Hub の https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/10a049aa52be で確かめてください。

## 回答 (2026-11-28 09:41、Work Hub から)

- 関節の向きはどう持たせますか: 剛体で持たせる（Müller 2020。各ボーンが位置、向き、慣性を持つ。コーンとねじれの制限を直接書け、ラグドールにもそのまま使える。実装は多い）
- 1 回の作業でどこまで進めますか: 先に 1、2、4、5 を作り（粒子、距離制約、衝突、selftest）、関節の角度制限 3 は別のタスクに分ける

## 自動実行メモ (2026-11-28 09:44)

Work Hub の自動実行 (セッション 805d6ed674c7、完了) が終わりましたが、status が doing のままだったので waiting に戻しました。結果は Work Hub の https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/805d6ed674c7 で確かめてください。

## 回答 (2026-11-28 09:45、Work Hub から)

- 関節の向きはどう持たせますか: 剛体で持たせる（Müller 2020。各ボーンが位置、向き、慣性を持つ。コーンとねじれの制限を直接書け、ラグドールにもそのまま使える。実装は多い）
- 1 回の作業でどこまで進めますか: 先に 1、2、4、5 を作り（粒子、距離制約、衝突、selftest）、関節の角度制限 3 は別のタスクに分ける

## 自動実行メモ (2026-11-28 11:22)

Work Hub の自動実行 (セッション 65be05e439b0、完了) が終わりましたが、status が doing のままだったので waiting に戻しました。結果は Work Hub の https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/65be05e439b0 で確かめてください。

## 回答 (2026-11-28 14:46、Work Hub から)

- 関節の向きはどう持たせますか: 剛体で持たせる（Müller 2020。各ボーンが位置、向き、慣性を持つ。コーンとねじれの制限を直接書け、ラグドールにもそのまま使える。実装は多い）
- 1 回の作業でどこまで進めますか: 先に 1、2、4、5 を作り（粒子、距離制約、衝突、selftest）、関節の角度制限 3 は別のタスクに分ける

## 自動実行メモ (2026-11-28 15:17)

Work Hub の自動実行 (セッション 1983b76b5585、完了) が終わりましたが、status が doing のままだったので waiting に戻しました。結果は Work Hub の https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/1983b76b5585 で確かめてください。

## 回答 (2026-11-28 16:50、Work Hub から)

- 関節の向きはどう持たせますか: 剛体で持たせる（Müller 2020。各ボーンが位置、向き、慣性を持つ。コーンとねじれの制限を直接書け、ラグドールにもそのまま使える。実装は多い）
- 1 回の作業でどこまで進めますか: 先に 1、2、4、5 を作り（粒子、距離制約、衝突、selftest）、関節の角度制限 3 は別のタスクに分ける

## 実装 (2026-11-28、自動実行)

1、2、4、5 を実装した。3 (関節の角度制限、剛体 XPBD) は `20261128-xpbd-rigid-joint-limits.md` に分けた。

- `Source/AppFramework/Gameplay/XpbdSolver.h/.cpp`: 粒子 (位置、前位置、速度、逆質量、半径) と距離制約
  (コンプライアンス、静止長)。Step(dt, bvh) は既定 10 サブステップ x 反復 1。各サブステップで予測、
  距離制約 (a~ = compliance / h^2、λ はサブステップごとに 0)、地面 y = 0 と TriangleBvh の三角形との衝突、
  v = (x - prev) / h、接触した粒子の接線速度の摩擦の順に行う。粒子同士の衝突はない。
- `RunXpbdSelfTest` (7 項目): pendulum_period、chain_length、compliant_stretch、ground、plate_20、plate_60、slope。
  chain_length は水平から落ちる鎖が振り抜けるときの最大の伸びが 0.0111 だったので、閾値を 2% にした。
- `gameplay.xpbd build [model=N] | chain at=x,y,z [count= length= radius= compliance=] | step [seconds=] |
  status | selftest` (DebugAnimCommands.cpp)。chain は先頭を固定する。描画はしない。

## 動作確認

- `python -I .claude/scenarios/20261125-xpbd-solver.py` (CrowdApp Release を Headless で起動し、最後に閉じる) が
  PASS、終了コード 0。selftest 7/7、地面に垂れる鎖 (沈まない、伸び < 1%)、地面の外での振り子、範囲外の引数の
  ERR を見る。CrowdApp Release のビルドが要る (`Tools/Build/build-app.ps1 -App CrowdApp -Configuration Release`)。
  2026-11-28 に一度流して PASS。
- Debug ビルドはしていない。`--config Debug` でも流せる。

## 動作確認の結果

2026-12-01 に確認した。

- `Source/NativeTools/Build/build-app.ps1 -App CrowdApp -Configuration Release`: OK (4.5 s)。
- `python -I .claude/scenarios/20261125-xpbd-solver.py`: 終了コード 0、PASS。
  - selftest 7/7 (pendulum_period、chain_length、compliant_stretch、ground、plate_20、plate_60、slope)。
  - 範囲外の引数 (chain 前の step、count=1、compliance=-1、seconds=0) はすべて ERR。
  - build で地面の三角形 12 枚、chain count=10 で粒子 10 / 距離制約 9。
  - step seconds=3 で鎖が地面に垂れ、沈まず、リンクの長さが保たれる。
  - 地面の外 (x=300) の鎖は step seconds=1 で固定点の下に振れ、接触なし、長さ保存。
  - アプリは close-app で wm_close により閉じた。
- 関節の角度制限 (やること 3) は `20261128-xpbd-rigid-joint-limits.md` に分けたため、この確認の対象外。
- 未確認: Debug ビルドでの実行 (描画はしないので見た目の確認はない)。
