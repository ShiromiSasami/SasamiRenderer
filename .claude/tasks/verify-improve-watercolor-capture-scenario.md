---
title: 水彩ポストプロセスの撮影と imgdiff 判定をシナリオにする
status: done
agent: claude
model: any
auto: true
priority: 3
created: 2026-11-24
updated: 2026-11-24
source: 20261108-watercolor-w2-toon-hard.md の動作確認 (3 回目)
---

## 背景

20261108-watercolor-w2-toon-hard の確認は 3 回に分けて行い、3 回とも ToonApp の撮影と imgdiff での比較を手で回した。
`.claude/scenarios/20261108-watercolor-w2-toon-hard.py` は dxc でのコンパイルと式のチェックだけを行い、実画面の判定は含まない。
dry=0.5 で効果がほぼ見えないという問題は、撮影した画像の changed を数えて初めて見つかった。

## やること

- ToonApp Release を `Tools/Debug/run-wsl.ps1 -App ToonApp -Configuration Release -Headless -Pipe <名前>` で起動するスクリプトを作る (PowerShell か python -I)。
- 起動後に `app.ui hide`、`camera.setTarget 0 1.5 -7.5`、`camera.setYawPitch 0 0.15` を送る。
- 次の条件を `debug.screenshot` で Build/tmp/ 以下に撮る: `render.watercolor 1`、`wobble=0 dry=0`、dry 0.25 / 0.5 / 0.75 / 1。
- `Tools/Debug/imgdiff.ps1` で基準と比べ、次を判定して終了コードで返す。
  - wobble=0 dry=0 の changed が 0。
  - changed が dry について単調に増え、dry=0.5 が dry=1 の 30〜70%。
  - dry=0.6 で、空 (y<220) と床 (y 470〜640) に変化した画素がない。
- 終了時に、自分で起動した PID を Stop-Process で止める (pipe に終了コマンドはない)。

## 完了条件

- スクリプト 1 本で、上の判定が終了コード 0 / 非 0 で出る。
- 今のコードで実行すると終了コード 0 になる。

## 対応 (2026-11-24)

- `.claude/scenarios/verify-improve-watercolor-capture-scenario.py` を追加した。ToonApp を専用 pipe 名で起動し、
  `render.watercolor 1` / `0` / `1 wobble=0 dry=0` / dry 0.25・0.5・0.75・1・0.6 を
  `Build/tmp/watercolor_capture_scenario/<Release|Debug>/` に撮って imgdiff.ps1 で判定する。
  設定ごとの判定のほか、水彩が効いていること (off と on の差が 0 でない) も見る。終了時に起動した PID を Stop-Process で止める。
- `Tools/Debug/imgdiff.ps1` に `-RowFrom` / `-RowTo` (比べる行の範囲) を足し、出力行の末尾に `changedPx=` / `pixels=` を足した。
  既存の項目と終了コードは変えていない (golden.ps1 の呼び方はそのまま使える)。
- 空と床の判定は、タスクの文言どおり差が 1 以上の画素を数える (前回の手作業では RGB 差の合計 > 24 で数えていた)。

## 動作確認

```
python -I .claude/scenarios/verify-improve-watercolor-capture-scenario.py
```

期待: 各判定が OK で、最後に PASS、終了コード 0。2026-11-24 に Release exe (11-24 09:57 ビルド) で 2 回流し、
2 回とも終了コード 0、changedPx は dry 0.25 / 0.5 / 0.75 / 1 で 268 / 620 / 977 / 1346 (860784 画素中、dry 0.5 は dry 1 の 46%)、
wobble=0 dry=0 は 0、dry 0.6 の空と床は 0。1 回あたり約 1 分。`--config Debug` は流していない。

## 動作確認の結果

2026-11-24 に別のセッションで確かめた。完了条件の 2 つはどちらも満たしている。

- `python -I .claude/scenarios/verify-improve-watercolor-capture-scenario.py` を流し、終了コード 0、最後の行は PASS、所要 47 秒。
  ToonApp Release を専用 pipe (pid 32952) で起動し、app.ui hide が 3 回続けて OK になってから撮影した。判定はすべて OK。
  off と on は差あり、wobble=0 dry=0 は changedPx 0、dry 0.25 / 0.5 / 0.75 / 1 は 268 / 620 / 977 / 1346 (860784 画素中) で単調に増え、
  dry 0.5 は dry 1 の 46%。dry 0.6 の空 (y<220) と床 (y 470〜640) は変化 0。数値は実装時の 2 回と一致した。
- 終了後に ToonApp のプロセスは残っていなかった (Get-Process ToonApp が空)。
- `Tools/Debug/imgdiff.ps1` の差分 (c6e05db) を読んだ。行範囲を指定しないときは全行を比べ、既存の出力項目と終了コード (0/1/2) は変わらない。
  増えたのは末尾の `changedPx=` / `pixels=` と、範囲が空のときの exit 2 だけ。golden.ps1 は流していない。
- 未確認: `--config Debug`。
