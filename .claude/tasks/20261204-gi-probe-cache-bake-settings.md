---
title: "GI プローブキャッシュがベイク時ではなく終了時の設定で保存される"
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-04
updated: 2026-12-09
source: "20260825-todo185 の実装レビュー (design / critic) で見つかった"
---
着手時にファイルの実パスと行番号を確かめ直す (2026-12-05 の照合で一致を確認できなかった)。

PBRApp はプローブを焼いたあとに `render.skyambient` や `render.gi sky=S` などベイクに効く設定を変え、再ベイクせずに終了すると、
終了時の設定ファイルのハッシュで古いベイク結果を保存する (`Sample/PBRApp/RenderingAppGiProbeCache.cpp:83`、
`RenderingAppSessionState.cpp`)。次回起動時は設定とハッシュが一致するので、違う設定で焼いたプローブが読み込まれる。
todo185 でフラットアンビエントがスカイアンビエント由来になり、影響する設定が 1 つ増えた (giSkyRadianceScale では以前から同じ)。

## やること
- ベイク時に使った値 (skyAmbient のフラット色、skyRadianceScale など) をプローブデータに持たせ、保存・復元で照合するか、
  ベイク後にこれらが変わったらキャッシュを保存しない形にする

## 完了条件
- 焼いた後にベイクに効く設定を変えて終了すると、次回起動時にキャッシュを使わず再ベイクする

## 統合
2026-12-09 に `20261209-merge-gi-probe-bugs.md` の段 1 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
