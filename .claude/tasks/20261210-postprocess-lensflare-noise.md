---
title: "pso-rhi-postprocess.py の lensflare mode 0 がノイズ床を超えず NG になる"
status: todo
agent: any
model: 
auto: true
priority: 3
created: 2026-12-10
updated: 2026-12-10
source: "2026-12-10 20261206-scenario-settings-ini-restore の確認で発見"
---

## 背景

2026-12-10 に `python -I .claude/scenarios/pso-rhi-postprocess.py` (Release、`--build` なし、PBRApp は 10:56 ビルド) を 3 回流し、3 回とも次の 1 行だけが NG で FAIL になった。ほかの判定はすべて OK だった。

```
NG FinalLit: lensflare mode 0 changes more pixels than the noise (changedPx=14901 (0.798%) floor=20592)
```

PBRApp はユーザーの保存状態 (`PBRApp.settings.ini` に `autoExposure = 0`、`[gi] enabled = 0` など) から起動している。このシナリオは `fresh_session` を使っていない。
ノイズ床が大きいのが保存状態のせいか、レンズフレア mode 0 の効きが小さいせいかは未確認。

## やること

- PBRApp の段を `lib.fresh_session` に入れ、露出 (`render.exposure auto off` → `render.exposure 1`) と太陽 (`light.dir 90 45`)、GI の焼き待ち (`lib.wait_gi_baked`) を
  `pso-rhi-effects-fog.py` と同じように自分で決める。
- それでも NG なら、撮った PNG (`--keep` があれば) で mode 0 のフレアが写っているかを見て、判定の画面範囲かフレアの強さを決め直す。

## 完了条件

- `python -I .claude/scenarios/pso-rhi-postprocess.py` (Release) が 2 回続けて PASS する。
