---
title: クラッシュハンドラ (SetUnhandledExceptionFilter + MiniDumpWriteDump) を入れる
status: doing
agent: any
model: 
auto: false
priority: 2
created: 2026-12-05
updated: 2026-12-08
source: "2026-12-05 棚卸しで 20261021-todo056 から分割"
---

## 背景
アプリにクラッシュハンドラが無い。2026-10-20 のスタックオーバーフローの調査では、自作の stackdump が要った。
関連: `20261116-dx-dump-files.md`。

## やること
- `SetUnhandledExceptionFilter` で例外を捕まえ、`MiniDumpWriteDump` で `.dmp` を書く。書き先は exe の隣ではなく `Build/tmp/` 系のログと同じ場所にするかを決める。
- スタックオーバーフローでも書けるように、専用スタックか別スレッドで書く。
- `<exe>.log` に `[Crash]` 行 (例外コードとダンプのパス) を残す。`[Exit]` 行の規則 (AGENTS.md) と矛盾しないようにする。
- 意図的にクラッシュさせるデバッグコマンドで確認する。

## 完了条件
- 意図的なクラッシュで `.dmp` とログ行が残り、VS で開いてスタックが読める。

## 実装 (2026-12-08)
- 書き先は `<exe>.log` と同じフォルダの `<exe>.dmp` にした (ログと並んで見つけやすく、Build/bin はコミットされない)。次のクラッシュで上書きする。書き込みは `<exe>.dmp.tmp` に書いてから置き換えるので、失敗しても前のダンプは残る。
- `Source/Application/CrashHandler.h` (新規、ヘッダーのみ)。RunApplication の冒頭で Install し、起動時に作ったスレッドがダンプを書く (スタックオーバーフローでも書ける)。`[Crash] code=... address=... thread=... dump=... written=1 error=0x00000000` を `<exe>.log` に直接追記する (DebugLogSystem のロックを避ける)。
- `app.crash <av|stack>` で意図的に落とせる。`.claude/scenarios/crash-handler-minidump.py --launch` が PBRApp Release で両方を約 20 秒で判定し、PASS した。
- 拾わないもの: デバッガー下、abort / std::terminate / CRT の invalid parameter・purecall、後からフィルターを差し替えるもの (ScriptApp の .NET は未確認)。
- 未確認: VS でダンプを開いてスタックが読めるか (この環境に cdb が無い)。
- CrashHandler.h は AppFramework.vcxproj に載せていない (vcxproj に他の作業の未コミット変更があるため。ヘッダーなのでビルドには不要)。
