---
title: "XPBD 凸包剛体の残り (辺どうしの接触・BVH・スリープ・一般凸包の慣性)"
status: done
agent: any
model: 
auto: true
priority: 2
created: 2026-12-05
updated: 2026-12-10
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

## 進捗 (2026-12-10)
- 段 1 済: 辺どうしの接触。SAT に辺の外積軸 (重み 1.05、同じ重なりなら面軸を優先) を足し、辺軸が勝ったら支持辺どうしの最近点 (Ericson 5.1.9) を押し出す。selftest `hull_edge_edge`。
- 段 2 済: 凸包と TriangleBvh、カプセルと凸包。カプセル (線分 + 半径) と三角形を `ConvexSide` として凸包と同じペアの解法に通す。三角形の法線は重み 0.5 で優先し、三角形を突き抜ける軸は使わない。selftest `hull_bvh`、`capsule_hull`。
- 段 3 済: スリープ。`XpbdSettings::sleepTime` (既定 0 = 切る。Ragdoll が姿勢と速度を外から書くため) と `sleepSpeed`。0.5 mm 以上の押し出し、Step 前の速度の設定、動いている関節の相手で起きる。selftest `sleep_rest`、`sleep_wake`。
- 実装レビューを受けて直した: 両端が凸包の外にある長いカプセルが細い箱をまたぐと接触が出なかった (線分を半径分ふくらませた凸包で切り取る。selftest `capsule_across_hull`)。関節でつながった剛体の片方が起きたら次のサブステップで鎖全体を起こす (selftest `sleep_joint_wake`)。凸包との接触でカプセルの速度を縮める処理と点ごとの摩擦が二重にかかっていたのを、カプセルに contact を立てないことで直した。`sleepTime` を 0 にした次の Step で眠った剛体が固定のまま 1 回残るのを直した。凸包の無い場面ではペア探しをしない。`ClosestPointSegment` の重複を `XpbdSolverInternal.h` にまとめた。
- 頂点の押し出し量を「相手の範囲の端まで」から「相手の外に出るまで」に変えた (辺軸で押すと箱が跳ね飛ばされていた)。
- 残り (段 4): 一般凸包の慣性。点群から凸包を作り (quickhull か総当たり)、四面体分割で体積・重心・慣性テンソルを求め、Jacobi 法で主軸に回して頂点と平面を重心・主軸の座標に移す。selftest を 1 件足す (例: 中心をずらした直方体の点群で質量特性が箱の式と一致する)。
- 残り (既知の制限): 頂点の押し出しが逐次なので、動く箱の上に 2 cm 以上から落とした箱が落ちた速さより速く跳ね返り、滑るか転げ落ちる (スリープと辺軸を切っても同じ)。2 mm からなら上に残るが数 cm 滑る。ペアごとに入った点をまとめて 1 回で押すなどの改善が要る。Voronoi 破片を積む前に直したい。
- Debug ビルドは未確認。

## 動作確認
### 段 1〜3 (辺どうし、BVH とカプセル、スリープ)
CrowdApp の Release をビルドし、シナリオで `gameplay.xpbd selftest` が全件通ること (24/24)、新しい 7 件 (`hull_edge_edge`、`hull_bvh`、`capsule_hull`、`capsule_across_hull`、`sleep_rest`、`sleep_wake`、`sleep_joint_wake`) と既存の hull_* が ok であること、鎖と手足の既存の確認が通ることを見る。

```verify
powershell -NoProfile -ExecutionPolicy Bypass -File Source/NativeTools/Compile/Build/build-app.ps1 -App CrowdApp -Configuration Release
python -I .claude/scenarios/20261125-xpbd-solver.py
```
目視: なし

## 自動実行メモ (2026-12-10 09:53)

## 動作確認の結果

Work Hub が `## 動作確認` のコマンドを流し、すべて終了コード 0 でした (目視の確認なし。AI のセッションは使っていません)。

- `powershell -NoProfile -ExecutionPolicy Bypass -File Source/NativeTools/Compile/Build/build-app.ps1 -App CrowdApp -Configuration Release` → 終了コード 0 (13.3 秒)

```
OK CrowdApp Release Build in 12.8 s (log: D:\Git\SasamiRenderer\Build\tmp\build_CrowdApp_Release.log)
```

- `python -I .claude/scenarios/20261125-xpbd-solver.py` → 終了コード 0 (2.4 秒)

```
-- launched CrowdApp Release pid=[59320] pipe=SasamiRenderer.XpbdScenario.17836
OK pipe ready (3 x gameplay.xpbd status -> OK in a row)
OK gameplay.xpbd selftest -> all checks pass
-- OK xpbd selftest: 24/24 passed
OK selftest lists 'hull_ground' as ok
OK selftest lists 'hull_stack' as ok
OK selftest lists 'hull_on_static' as ok
OK selftest lists 'hull_broadphase' as ok
OK selftest lists 'hull_edge_edge' as ok
OK selftest lists 'hull_bvh' as ok
OK selftest lists 'capsule_hull' as ok
OK selftest lists 'capsule_across_hull' as ok
OK selftest lists 'sleep_rest' as ok
OK selftest lists 'sleep_wake' as ok
OK selftest lists 'sleep_joint_wake' as ok
OK gameplay.xpbd step -> ERR chain or limb first (fresh process)
OK gameplay.xpbd chain at=0,1,0 count=1 -> ERR count range
OK gameplay.xpbd chain at=0,1,0 compliance=-1 -> ERR compliance
OK gameplay.xpbd build -> ground triangles
-- build: tris=131072
OK gameplay.xpbd chain at=0,0.5,0 count=10 length=0.2 -> 10 particles, 9 distances
OK gameplay.xpbd step seconds=0 -> ERR seconds range
OK gameplay.xpbd step seconds=3 -> drapes onto the ground (no sinking, links keep length)
OK gameplay.xpbd chain at=300,5,0 count=10 length=0.2 -> chain off the ground
OK gameplay.xpbd step seconds=1 -> swings below the pin, no contacts, links keep length
OK gameplay.xpbd limb at=0,1,0 length=0.05 -> ERR length range
OK gameplay.xpbd limb at=0,1,0 swing=200 -> ERR swing range
OK gameplay.xpbd limb at=300,5,0 count=3 length=0.4 swing=30 twist=20 -> 3 bodies, 3 joints
OK gameplay.xpbd step seconds=2 -> limits held, joints closed, hangs below the pin
OK gameplay.xpbd limb at=0,0.3,0 count=3 length=0.4 -> limb over the ground
OK gameplay.xpbd step seconds=3 -> rests on the ground (no sinking)
-- close pid=59320 method=wm_close windows=1 ms=192
PASS
```
