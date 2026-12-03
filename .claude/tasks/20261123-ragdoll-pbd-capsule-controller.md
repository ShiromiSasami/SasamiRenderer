---
title: ラグドール / PBD / カプセルキャラクターコントローラ
status: done
agent: any
model: 
auto: true
priority: 2
created: 2026-11-23
updated: 2026-11-25
source: 20261019-todo222 の回答 (2026-11-23 Work Hub)
---

親タスク: `20261019-todo222.md`（ゲーム・アニメーション機能追加）の「次の候補」から切り出した。

## 背景

キャラクターの物理まわりが無い。CharacterMovement（`AppFramework/Gameplay/`）は GroundQuery を差し替えて
地面を判定するだけで、壁や段差との衝突は無い。ラグドールは CharacterAnimator の姿勢と相互に受け渡す必要があり、
`20261123-character-animator-skinning.md` が済んでから描画で確かめられる。

## 参考

- Müller, Heidelberger, Hennix, Ratcliff, "Position Based Dynamics", 2007
- Macklin, Müller, Chentanez, "XPBD: Position-Based Simulation of Compliant Constrained Dynamics", 2016
- Jolt Physics `CharacterVirtual`（MIT）、PhysX Character Controller（BSD-3）は設計の参考にだけ使う

## やること（案、着手前に計画を詰める）

1. カプセルキャラクターコントローラ: カプセルを三角形メッシュに対して collide-and-slide（反復で押し出し、法線で速度を投影）、段差の上り、斜面の角度制限、地面へのスナップ。三角形は既存の StaticModel から取る。
2. XPBD ソルバ: 粒子、距離制約、関節の角度制限（コーン + ねじれ）、地面と静的メッシュの衝突。
3. ラグドール: 骨ごとにカプセルを置き（AutoConfigureHumanoid と同じ名前推定）、アニメ姿勢から物理へ、物理から姿勢へ受け渡す。ブレンドで起き上がりに戻す。
4. selftest とデバッグコマンド。

## 未確定

- 衝突の加速構造（BVH）を新しく作るか、SWRT の BVH を CPU で読むか。
  → 2026-11-25: CPU 用に新しく作った（`AppFramework/Gameplay/TriangleBvh`）。SWRT の BVH は GPU バッファで、
  CPU から引くには読み戻しが要るため使わなかった。

## 実施内容（2026-11-25）

範囲は「やること」の 1（カプセルコントローラ）と 4（selftest とデバッグコマンド）に絞った。
2（XPBD）は `20261125-xpbd-solver.md`、3（ラグドール）は `20261125-ragdoll.md` に分けた。

- `Source/AppFramework/Gameplay/TriangleBvh.h/.cpp`: 静的モデルの三角形を world 空間で集めた CPU BVH。
  重心の最長軸で中央値分割し、葉は 4 三角形以下。対象は読み込み済み（Ready）の StaticModel で、
  dynamicVertices のメッシュは除く。AABB 重なりのクエリを持つ。
- `Source/AppFramework/Gameplay/CapsuleCharacterController.h/.cpp`: 直立カプセルの collide-and-slide。
  Position は足元。移動を radius/2 以下のサブステップに分け、各サブステップで近い三角形から押し出す。
  walkable な接触（法線 y >= cos(maxSlope)）は真上へ押して接地、急な面は水平にだけ押す（登れない）、天井は法線方向。
  段差は「上げる → 前進（少なくとも 1 radius）→ 下げる」を試し、walkable な地面に着いて前へ進み、
  開始時より高くなったときだけ採る（高さの条件が無いと、壁へ斜めに当たったときに壁沿いへ 1 radius 余分に進んでいた。
  レビューで見つけ、selftest の wall.slide で stepped=0 を確かめるようにした）。
  接地していて上昇していなければ snapDistance まで地面へ吸着する。Jolt CharacterVirtual / PhysX CCT は設計の参考のみ。
- `DebugAnimCommands.cpp`: `gameplay.capsule build [model=N] | spawn at=x,y,z [radius= height= slope= step= snap=] |
  move dir=x,y,z [speed=3] [seconds=1] | jump [speed=5] | status | selftest`。move は 1/60 s 固定で同期実行（描画なし）。
  slope は 89 度まで（90 度近くでは walkable の閾値 cos が 0 に近づき、壁を地面として扱うため）。
- selftest（12 項目）: segtri, bvh.query（総当たりと一致）, flat.land, flat.walk, wall.slide, step.up, step.tooHigh,
  slope.30, slope.60, snap.on, snap.off, ceiling。

対応していないもの: 動く足場、他キャラとの衝突、カプセルの回転、radius/2 より薄い壁の高速すり抜け、描画。

## 動作確認

CrowdApp Release を事前にビルドしておく（`Tools/Build/build-app.ps1 -App CrowdApp -Configuration Release`）。

```
python .claude/scenarios/20261123-ragdoll-pbd-capsule-controller.py [--config Release|Debug]
```

CrowdApp を -Headless・専用パイプで起動し、次を確かめて閉じる。全部 OK なら最後に PASS、exit 0。

1. `gameplay.capsule selftest` → `OK capsule selftest: 12/12 passed`
2. spawn 前の `move` → `ERR spawn first`
3. `build` → 地面（上面 y=0、x/z は ±210）の三角形が入る（hi の y が 0、x が 210）
4. `spawn ... radius=0.5 height=0.8` → `ERR need height >= 2*radius and slope <= 89`
5. (0,2,0) に spawn して 1 秒落とす → y≈0 で grounded=1
6. +x へ 3 m/s で 1 秒 → 3 m 進み、y はそのまま、airborne=0
7. 5 m/s でジャンプ → 0.5 秒後 y > 1.1、さらに 1.5 秒後に y≈0 へ着地
8. 地面の外 (300,2,0) で 1 秒 → 自由落下（y < -2.5、grounded=0）

2026-11-25 に Release で 2 回流し、2 回とも PASS（exit 0）。段差条件と slope 上限を直した後に再ビルドし、
もう 2 回流して 2 回とも PASS。Debug では流していない。

コミットについて: 新規ファイル（TriangleBvh / CapsuleCharacterController / シナリオ / タスク）だけをコミットした。
`DebugAnimCommands.cpp`（gameplay.capsule コマンド）、`AppFramework.vcxproj(.filters)`（2 ファイルの登録）、README.md は
他のセッションの未コミット変更と同じハンクに混ざっているため、作業ツリーに残してある。これらを一緒にコミットするまで、
コミット済みの状態だけでは新規ファイルはビルド対象に入らず、シナリオも通らない。
目で見る確認は無い（カプセルは描画しない）。

## 動作確認の結果

2026-11-25、作業ツリー（未コミットの DebugAnimCommands.cpp / vcxproj を含む）で確認した。

- `Tools/Build/build-app.ps1 -App CrowdApp -Configuration Release` → `OK CrowdApp Release Build in 1.8 s`（差分なし）
- `python -I .claude/scenarios/20261123-ragdoll-pbd-capsule-controller.py` → exit 0、末尾 `PASS`
  - selftest `OK capsule selftest: 12/12 passed`
  - spawn 前の move → `ERR spawn first`
  - build → `tris=12 nodes=7`、上面 y=0
  - radius=0.5 height=0.8 → ERR、(0,2,0) から落下して y=0 に接地、+x 3 m/s 1 秒で 3 m、ジャンプ 0.5 秒後 y>1.1、
    1.5 秒後に y=0 へ着地、(300,2,0) では自由落下（y<-2.5、airborne）
  - `close pid=34760 method=wm_close`（プロセスは残っていない）
- 手順 1〜8 はすべて満たした。Debug は流していない（タスクの手順に Debug は求められていない）。

ユーザーに確かめてほしいこと: 実装の記述どおり、`DebugAnimCommands.cpp` と `AppFramework.vcxproj(.filters)`、README.md の
変更は未コミットのまま。コミット済みの状態だけではこの機能はビルドに入らないので、他セッションの変更と合わせてコミットしてほしい。
