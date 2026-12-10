---
title: クラッシュハンドラ (SetUnhandledExceptionFilter + MiniDumpWriteDump) を入れる
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-12-05
updated: 2026-12-10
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

## スタックの確認 (2026-12-10)
- この環境の WinDbg (Store 版) に `amd64\cdb.exe` が入っていた。シナリオが各ダンプを cdb で開き (`-y <exeDir> -c ".ecxr;kn 40"`)、例外時のスタックに `RegisterAppCommands` (av) と `OverflowStack` (stack) が出ることを判定するようにした。PBRApp Release で 18 項目すべて OK (.ecxr が例外コンテキストを取れたかも判定)。
- VS 自体では開いていない (同じ PDB で cdb が関数名まで解決したので、VS でも読めるとみなす)。
- CrashHandler.h の vcxproj 登録は見送ったまま (AppFramework.vcxproj に他の作業の未コミット変更がある)。

## 動作確認
```verify
python -I .claude/scenarios/crash-handler-minidump.py --launch
```
PBRApp Release が実行中でないこと (実行中だと NG を出す)。全行 OK と `PASS` で終了コード 0。
目視: なし

## 自動実行メモ (2026-12-08 21:28)

Work Hub の自動実行 (セッション fb3e468bb0a7、完了) が終わりましたが、status が doing のままだったので waiting に戻しました。結果は Work Hub の https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/fb3e468bb0a7 で確かめてください。

## 回答 (2026-12-09 00:13、Work Hub から)

一覧の「承認」で、書かれている内容のまま承認しました

## 自動実行メモ (2026-12-10 03:54)

## 動作確認の結果

Work Hub が `## 動作確認` のコマンドを流し、すべて終了コード 0 でした (目視の確認なし。AI のセッションは使っていません)。

- `python -I .claude/scenarios/crash-handler-minidump.py --launch` → 終了コード 0 (20.7 秒)

```
OK RunApplication installs the crash handler
OK app.crash is registered
OK [av] app reached Running (app.ready -> ready=1)
OK [av] app.crash av got no OK reply
OK [av] PBRApp exited after the crash
OK [av] exe.log has a [Crash] line with code=0xC0000005 written=1
OK [av] the [Crash] line names PBRApp.exe.dmp
OK [av] PBRApp.exe.dmp written by this run (MDMP, > 4 KB)
OK [av] cdb .ecxr found the exception context
OK [av] cdb stack of the exception names RegisterAppCommands
OK [stack] app reached Running (app.ready -> ready=1)
OK [stack] app.crash stack got no OK reply
OK [stack] PBRApp exited after the crash
OK [stack] exe.log has a [Crash] line with code=0xC00000FD written=1
OK [stack] the [Crash] line names PBRApp.exe.dmp
OK [stack] PBRApp.exe.dmp written by this run (MDMP, > 4 KB)
OK [stack] cdb .ecxr found the exception context
OK [stack] cdb stack of the exception names OverflowStack
PASS
```
