---
title: "水面シミュレーションの Wave Speed / Damping と substep 上限を pipe から扱えるようにする"
status: done
agent: claude
model: 
auto: true
priority: 3
created: 2026-11-24
updated: 2026-11-24
source: "20260810-todo205 の動作確認 (2026-11-24) で見つけた確認手段の不足"
---

## 背景
20260810-todo205 (高さ場の水のサブステップ化) を動作確認したとき、次の 2 点を pipe から確かめられなかった。

- Wave Speed と Damping は FluidApp の Water タブのスライダー (`Samples/FluidApp/FluidApp.cpp:146,150`) でしか変えられない。pipe にはコマンドが無い。このため「Wave Speed 20 でスプラッシュしても発散しない」は UI 操作でしか確かめられない。
- サブステップが上限 16 に当たったことは `OutputDebugStringA` に出るだけ (`Source/Renderer/Fluid/FluidHeightfieldSim.cpp:556-565`)。exe.log にも status にも出ないので、ヒッチで上限に当たったかを数値で判定できない。

## やること
- `fluid.water [speed= damping=] | status` のようなデバッグコマンドを足す。status では、直近フレームのサブステップ数、上限に当たった回数、切り捨てた時間を返す。
- 上限に当たったときのログを exe.log にも出す (アプリのログ関数を使う)。
- 20260810-todo205 のシナリオか新しいシナリオに、FluidApp を起動して speed=20 でスプラッシュし、status と撮影で判定する手順を足す。発散の判定方法は未定 (高さの読み出しが無いので、画像で見るか、GPU 読み出しのコマンドを足すかを決める)。

## 対応内容 (2026-11-24)
- `fluid.water [speed=C] [damping=D] | status` を足した (`Samples/FluidApp/FluidWindCommands.cpp`)。speed は 0 より大きい値、damping は 0 以上 1 以下の値だけを受け付け、それ以外は ERR を返す。status は sim= speed= damping= cell= substeps= maxSubsteps= dt= subDt= simulated= truncated= courant= updates= capHits= totalTruncated= を返す。courant は今の speed と直近フレームの subDt から計算するので、speed を変えた返答では次のフレームの値と一致しない (次の status で確かめる)。
- 上限に当たったときの行を `Foundation::DebugLog` で exe.log にも出すようにした。出すのは 1 回目と 100 回ごと (`FluidHeightfieldSim.cpp`)。
- 発散は画像で判定する。スプラッシュの 3 s 後の撮影と calm の撮影の差 (changed>8) が 50% 未満なら発散なしとする。高さの GPU 読み出しは足していない。

## 動作確認
- 手順: FluidApp Release をビルドしてから `python -I .claude/scenarios/verify-improve-fluid-water-wave-speed-command.py --launch` を実行する (`--config Debug` も指定できる)。
- 期待結果: 全手順 OK で最後に PASS、exit 0。2026-11-24 の実行結果は substeps=3、courant=0.4、splash 3 s 後の changed>8 は 17.2%、fluid.bistro の後は capHits=1、totalTruncated=5.978。
- ログ: `Build/bin/x64/Release/FluidApp.exe.log` で `[FluidWater] substep cap:` を探す。撮影は `Build/tmp/fluid_water_scenario/Release/` に出る。
- 目視: splash_3s.png で、水面が滑らかに波打ち、スパイクや全面のノイズが無いこと。

## 動作確認の結果 (2026-11-24)
- `Tools/Build/build-app.ps1 -App FluidApp -Configuration Release` は差分なしで 1.7 s で OK。
- `python -I .claude/scenarios/verify-improve-fluid-water-wave-speed-command.py --launch` は exit 0、PASS、約 25 秒。全手順 OK。
  - speed=0 / damping=2 / speed=abc はどれも ERR。speed=20 damping=0.995 は OK。
  - speed 20 の status: substeps=3 courant=0.426667 capHits=0。
  - splash 0.3 s 後の changed>8 は 20.97%、3 s 後は 19.25% (50% 未満なので発散なし)。status に nan/inf なし。
  - fluid.bistro の後: capHits=1、totalTruncated=6.103、FluidApp.exe.log に `[FluidWater] substep cap` が増えた。
- 目視: `Build/tmp/fluid_water_scenario/Release/splash_3s.png` を見た。水面は滑らかに波打ち、スパイクや全面のノイズはない。
  波の谷で床のグレーが水面から見えている箇所がいくつかある (浅いプールの谷が床より下がっていると推測。発散の兆候ではない)。
- ユーザーに確かめてほしいこと: Water タブの Wave Speed / Damping スライダーと `fluid.water` の値が食い違わないか (UI は見ていない)。
