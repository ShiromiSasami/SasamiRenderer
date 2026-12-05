---
title: "GI プローブ球表示中の DEVICE_HUNG (1 回だけ発生) を調べる"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-05
updated: 2026-12-05
source: "20260903-todo111 の動作確認中に発見"
---
## 背景

todo111 (疎なプローブ配置) のシナリオ `.claude/scenarios/gi-probe-sparse.py` を流したとき、1 回だけ GPU がハングした。
sparse レイアウトでベイクを終え、`render.gbuffer 0` と `render.gi probes 1` でプローブ球を表示して 2 枚撮ったあと、数秒で
`Present failed (hr=0x887A0005, device removed reason=0x887A0006)` が出た (Release、`Build/bin/x64/Release/PBRApp.exe.log`、当時の 8163 行)。
続く `render.gi probes 0` がタイムアウトし、dense のベイクが "probe dispatch failed" で止まった。

その後、同じシナリオを 3 回流しても、球の表示だけを dense / sparse で 40 秒続けても再現しなかった。
疎配置の変更が原因か、もともとある別の問題かは分かっていない。

## やること

1. Debug ビルドで debug layer (必要なら GPU-based validation) を有効にし、sparse で球の表示を繰り返して再現を試す。
2. 再現したら、最初のエラーと、そのフレームで動いていたパス (球の描画、ベイク、流体など) を特定する。
3. 再現しないときは、再現条件が分からない旨を書いて閉じるかをユーザーに聞く。

## 完了条件

- 原因を特定して直したか、再現しないことを Debug + debug layer で確かめて記録した。
