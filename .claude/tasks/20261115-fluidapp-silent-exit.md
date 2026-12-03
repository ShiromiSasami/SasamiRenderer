---
title: FluidApp がエラーなしで勝手に終了する原因を調べる
status: done
agent: any
model:
auto: false
priority: 3
created: 2026-11-15
updated: 2026-12-01
source: タスク 20261109-water-fog-sheet (FG-1) の確認中に見つけた
---

## 背景
2026-11-15 21:13、FluidApp Release (専用パイプ FogFG1、`fluid.fog on`、`fluid.wind add` で風源 1 個、
`render.fog froxel`) が、最後のパイプコマンドから約 1 分後に終了した。ログ
(`Build/bin/x64/Release/FluidApp.exe.log`) は普通の fps 行のあと、エラー行なしで RhiResourceTrace の破棄に入っている。
終了させる操作はしていない。AGENTS.md の W-5 (2026-11-07) にも「風源を足して約 3 秒後に同じ形で終了、再現せず」とある。
外部から閉じられた可能性 (別の作業やユーザー) は否定できていない。

## やること
- 終了の経路 (WM_CLOSE / WM_QUIT / 終了要求の受け口) にログを足し、どこから終了したかを残す。
- 風源あり / なしで長めに動かして再現するかを見る。

## 完了条件
- 終了の発生元がログで分かること。再現しないならその試行条件を記録する。

## メモ (2026-11-18)
終了経路のログは `20261110-pbrapp-silent-exit` で ApplicationCore に足した (`[Exit]` 行、AGENTS.md「Exit trail」)。FluidApp も同じコードを通る。
残りは、風源あり / なしで長めに動かして再現するかを見ること。

## 試行 (2026-11-28)
シナリオ `.claude/scenarios/20261115-fluidapp-silent-exit.py` で、FluidApp Release を 2 回起動して放置した。
どちらも run-wsl.ps1 の -Headless と専用パイプを使い、ほかの FluidApp は動いていない状態で行った。
放置中はパイプにコマンドを送らず、2 秒ごとに tasklist でプロセスが生きているかを見た。

| 試行 | 送ったコマンド | 放置 | 結果 |
|------|----------------|------|------|
| wind | `fluid.fog on`, `render.fog froxel`, `fluid.windwave on`, `fluid.wind add -2 0.85 0 6 0 0 r=3` (寿命なしの風源) | 300 s | 生存。sceneFrames=30266 |
| nowind | `fluid.fog on`, `render.fog froxel` | 180 s | 生存。sceneFrames=18066 |

どちらの試行でも、放置後の `fluid.fog status` は OK を返した。close-app.ps1 は wm_close で閉じた (180 ms / 147 ms)。
ログの `[Exit]` は `WM_CLOSE received` → `WM_DESTROY` → `WM_QUIT received (exit code 0)` の順に出た。
最後の行は `main loop ended: first reason="WM_CLOSE received ..."` で、終了の発生元がログに残ることを確かめた。

結論として、11-15 と W-5 の条件をそろえても、今回の 300 s と 180 s の試行では勝手に終了しなかった。
原因はまだ分かっていない。次に同じ終了が起きれば、`[Exit]` の first reason を見れば発生元が分かる。
`[Exit]` 行が 1 行もなくログが破棄処理で終わっていれば、メインループの外から終了したことになる。

## 動作確認
- `python -I .claude/scenarios/20261115-fluidapp-silent-exit.py --launch` を流す (約 9 分。FluidApp Release がビルド済みで、ほかの FluidApp.exe が動いていないこと)。
  - 期待する結果は終了コード 0 で、最後の行が `PASS`。
  - 各試行で `still running after N s idle` と `after close-app: first reason is WM_CLOSE` が OK になること。
- 放置中に終了した場合は NG になり、そのときの `[Exit]` 行が `-- [wind] log:` として出る。これが原因を調べる手がかりになる。

## 動作確認の結果
2026-12-01 に `python -I .claude/scenarios/20261115-fluidapp-silent-exit.py --launch` を流した (FluidApp Release、exe は 2026-11-29 23:30 のビルド、ほかの FluidApp なし)。
終了コード 0、最後の行は `PASS`、所要 487 秒。

| 試行 | 放置 | 結果 | close-app 後の first reason |
|------|------|------|------------------------------|
| wind (fog + froxel + windwave + 寿命なしの風源) | 300 s | 生存、`fluid.fog status` OK | `WM_CLOSE received` (sceneFrames=30148、wm_close 140 ms) |
| nowind (fog + froxel) | 180 s | 生存、`fluid.fog status` OK | `WM_CLOSE received` (sceneFrames=18077、wm_close 142 ms) |

どちらも `[Exit]` 行が WM_CLOSE → WM_DESTROY → WM_QUIT → `main loop ended` の順に出ており、終了の発生元がログに残ることを確かめた。
今回も勝手な終了は再現しなかった。完了条件の「再現しないなら試行条件を記録する」は、上と 2026-11-28 の試行の表で満たしている。
原因は未確認のまま。次に同じ終了が起きたら exe.log の `[Exit]` の first reason を見る (`[Exit]` 行がなければメインループの外からの終了)。
