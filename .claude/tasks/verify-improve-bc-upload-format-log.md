---
title: "BC アップロードのログにフォーマットごとの件数を出し、BC4/5 が UNORM で作られたことをシナリオで判定する"
status: done
agent: claude
model: 
auto: true
priority: 3
created: 2026-11-27
updated: 2026-12-01
source: "20260823-todo196 の動作確認"
---

## 背景

20260823-todo196 の確認では、exe.log の `[SceneTexture] BC upload #<n> fmt=` が 1 回目と 100 回ごとにしか出ないため、
BC5 の法線マップ (DXGI 83/84) が sRGB ではなく UNORM (83) で作られたことをログから確かめられなかった。
目で見る確認 (Bistro の赤いオーニング) に頼っている。

## やること

- 読み込みが落ち着いたあとに、DXGI フォーマットごとの BC アップロード件数を 1 行で出す
  (例: debug コマンドの出力、または `[SceneTexture] BC upload totals fmt72=.. fmt77=.. ...` のログ行)。
- `.claude/scenarios/20260823-todo196.py` に、BC4/BC5 の sRGB 値 (存在しない DXGI 値だが念のため) が 0 件で、
  Bistro を読み込んだ場合は BC5 UNORM (83) が 1 件以上あることの判定を足す。PBRApp の既定シーンに Bistro が入っているかも確かめる。

## 完了条件

- シナリオが上の判定込みで PASS し、出力にフォーマットごとの件数が出る。

## 自動実行メモ (2026-11-27 22:15)

Work Hub の自動実行 (セッション 9703773a92cf、完了) が終わりましたが、status が doing のままだったので waiting に戻しました。結果は Work Hub の https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/9703773a92cf で確かめてください。

## 回答 (2026-11-28 09:44、Work Hub から)

一覧の「承認」で、書かれている内容のまま承認しました

## 実装 (2026-11-28)

- `SceneSubmitter.cpp` は、BC テクスチャのアップロードを DXGI フォーマットごとに数える (`m_blockTextureUploadsByFormat`)。
  アップロードのバッチで件数が増えたら、`[SceneTexture] BC upload totals n=<n> fmt<dxgi>=<count> ...` を exe.log に 1 行出す。
- シナリオは最後の totals 行を待つ。その行が 5 秒変わらなくなったら、次の 3 点を判定する。
  - フォーマットごとの件数の合計が n と一致する
  - BC の DXGI 値以外の値が無い
  - Bistro が読み込まれていれば fmt83 (BC5 UNORM) が 1 件以上ある
- PBRApp の既定シーンには Bistro が入っている。`RenderingAppScene.cpp:125` が同期で読み込み、ログを出すのは失敗したとき (`:128`) だけ。
  最初の版のシナリオはログの `BistroExterior` で Bistro を判定していたので、この判定が働いていなかった。
  今は「`Bistro model load failed` の行が無い」を Bistro 読み込み済みとみなす。
- 2026-11-28 の実行結果は `n=385 fmt71=3 fmt72=106 fmt77=128 fmt78=36 fmt83=112` で、PASS した。
  sRGB の BC5 値 (存在しない DXGI 値) は 0 件だった。

## 動作確認

- `python -I .claude/scenarios/20260823-todo196.py` を流す (約 25 秒)。期待する結果は次のとおり。
  - 終了コードが 0 で、最後に `PASS` が出る
  - `-- BC upload totals: n=... fmt83=...` の行が出る
  - `-- Bistro loaded in this run: True` の行が出る
  - `OK BC5 UNORM (fmt83) uploaded at least once` の行が出る
- 前提として、PBRApp Release の exe が SceneSubmitter の変更を含むビルドであること (2026-11-27 22:49 のビルドで確認済み)。

## 動作確認の結果

2026-12-01 に確認した。

- `build-app.ps1 -App PBRApp -Configuration Release` は差分なしで 5.0 秒で終わった (exe は最新)。
- `python -I .claude/scenarios/20260823-todo196.py` は終了コード 0 で、最後に `PASS` が出た。
  - `-- BC upload totals: n=385 fmt71=3 fmt72=106 fmt77=128 fmt78=36 fmt83=112` (2026-11-28 の結果と同じ件数)
  - `OK totals add up to n`、`OK no BC upload with a non-BC / non-existent sRGB DXGI value`
  - `-- Bistro loaded in this run: True`、`OK BC5 UNORM (fmt83) uploaded at least once`
  - アプリは close-app で閉じた (`method=wm_close`)。
- 完了条件 (判定込みで PASS し、フォーマットごとの件数が出る) を満たす。
