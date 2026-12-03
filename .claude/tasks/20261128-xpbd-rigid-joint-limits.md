---
title: XPBD の剛体と関節の角度制限（コーン + ねじれ）
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-11-28
updated: 2026-12-02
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

## 自動実行メモ (2026-11-28 20:34)

Work Hub の自動実行 (セッション 7a892c8b289f、完了) が終わりましたが、status が doing のままだったので waiting に戻しました。結果は Work Hub の https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/7a892c8b289f で確かめてください。

## 回答 (2026-11-29 19:35、Work Hub から)

一覧の「承認」で、書かれている内容のまま承認しました

## 自動実行メモ (2026-11-29 20:10)

Work Hub の自動実行 (セッション 20ddba8b7c36、完了) が終わりましたが、status が doing のままだったので waiting に戻しました。結果は Work Hub の https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/20ddba8b7c36 で確かめてください。

## 回答 (2026-12-01 07:52、Work Hub から)

一覧の「承認」で、書かれている内容のまま承認しました

## 実装 (2026-12-02 自動実行)

- `Source/Application/Gameplay/XpbdSolver.h/.cpp`: 剛体 `XpbdBody` (位置・向き・前の状態・慣性・カプセル形状)、関節 `XpbdJoint` (取り付け点の一致、スイングのコーン制限、ねじれ制限)、カプセルの地面・TriangleBvh 衝突を足した。Müller 2020 Algorithm 2 を粒子と同じサブステップのループに入れた。`CapsuleInvInertia`、`XpbdJointAngles` を足した。selftest は 7 → 13 項目 (剛体の振り子周期、コーン 30 度、ねじれ 20 度、カプセルの地面・板・箱の凸エッジ)。レビューを受けて、三角形の平面の裏でも辺の外側にある点は押し戻さないようにした (凸エッジで 5.3 m/s 跳ね上がっていた)。
- `Source/Application/Debug/RemoteControl/DebugAnimCommands.cpp`: `gameplay.xpbd limb at=x,y,z [count=3 (1..20) length=0.4 radius=0.05 swing=45 twist=20]` を足し、status に bodies / joints / maxSwingDeg / maxTwistDeg / jointError / limitExcessDeg / bodyMinBottomY / lastBody を足した。step の空のときの返答は `ERR chain or limb first`。
- シナリオ `.claude/scenarios/20261125-xpbd-solver.py` に limb の確認 6 項目を足した。ノートは `Docs/Notes/animation.md`。
- コミットはしていない。XpbdSolver は別の作業の AppFramework → Application の移動 (index に載った未コミットの rename) の途中にあり、コミットするとその移動が混ざるため (c76009b の件と同じ問題を避けた)。

確かめたこと: selftest 13/13 をスタンドアロン (BVH は総当たりのスタブ、cl /W4 /WX) で実行して通過。DebugAnimCommands.cpp と XpbdSolver.cpp は AppFramework.vcxproj の Release で単体コンパイルが通った。
確かめていないこと: アプリのリンクと実行。2026-12-02 時点で Renderer ライブラリが別の作業の途中の変更 (`RendererGIBakeStep.cpp` で m_probeGrid などが未定義、204 件) でビルドできない。シナリオは未実行。Debug ビルドも未実行。

## 動作確認

1. Renderer がビルドできる状態になってから `Source/NativeTools/Build/build-app.ps1 -App CrowdApp -Configuration Release` が成功する (ログ `Build/tmp/build_CrowdApp_Release.log` に error 行がない)。
2. `python -I .claude/scenarios/20261125-xpbd-solver.py` が終了コード 0 で終わる (selftest は `13/13 passed`、limb の 6 項目が OK)。
3. 可能なら Debug でも同じシナリオを `--config Debug` で流す。

## 動作確認の結果

2026-12-02 に確認し、すべて満たした。

1. `build-app.ps1 -App CrowdApp -Configuration Release` は `OK CrowdApp Release Build in 90.0 s`。ログに ` error ` の行はない (Renderer のビルド不能は解消していた)。
2. `python -I .claude/scenarios/20261125-xpbd-solver.py` は終了コード 0、約 3.5 秒で PASS。selftest は `13/13 passed`。limb の 6 項目 (length / swing の範囲外エラー、3 bodies 3 joints、step 2 秒後に maxSwingDeg<=30.5・maxTwistDeg<=20.5・limitExcessDeg<0.5・jointError<0.01、地面上の limb が沈まない) はすべて OK。鎖の既存項目も OK。close-app は `method=wm_close`。
3. `build-app.ps1 -App CrowdApp -Configuration Debug` は 78.3 秒で成功。`--config Debug` のシナリオも終了コード 0、約 6.7 秒で同じ全項目 PASS。

未確認: 実装メモにあるとおり変更は未コミット (AppFramework → Application の移動と混ざるため)。コミットは別に要る。
