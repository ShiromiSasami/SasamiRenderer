---
title: "anim.character の確認手順をシナリオにして、pipe の応答を自動で判定する"
status: done
agent: claude
model: 
auto: true
priority: 3
created: 2026-11-24
updated: 2026-11-24
source: 20261123-character-animator-skinning の動作確認 (2026-11-24)
---

2026-11-24 の確認では、`anim.character` の on / off / status、clip 名、drive / rootmotion の値を pipe.ps1 で 1 行ずつ手で送り、
応答の文字列を目で読んで判定した。どれも応答の文字列だけで決まるので、スクリプトにできる。

やること

- `.claude/scenarios/` か Tools/Debug に、PBRApp を起動して次を送り、期待する応答かを判定するスクリプトを置く。
  - `anim.character status` が `animator=0 clips=3`。
  - `on clip=2 rootmotion=0` が `state=Run` と `pos=1.200,0.000,0.300` を含み、数秒後の status で time が 0 でなく pos が変わらない。
  - `on clip=2 drive=0` が `drive=0`、`drive=2` が `ERR drive must be 0 or 1`。
  - `clip=0` が `state=Survey`、`clip=walk` が `state=Walk`、`clip=nosuch` が `ERR clip not found`。
  - `off` の後の status が `animator=0`。
- Debug では起動後しばらく `ERR timeout` が返るので、OK が返るまで待ってから始める。
- 画面の確認用に `camera.setTarget 1.2 3.4 -1.6;;camera.setYawPitch 0 1.0` で on / off のスクリーンショットを Build/tmp に残す (判定は人が行う)。

## 対応 (2026-11-24)

`.claude/scenarios/verify-improve-anim-character-scenario.py` を置いた。run-wsl.ps1 で PBRApp を headless、専用の pipe 名
(`SasamiRenderer.AnimScenario.<pid>`) で起動し、`anim.character status` が OK を返すまで 2 秒おきに送り直してから (最大 180 秒)、
上の項目を 1 行ずつ OK / NG で判定する。最初に `anim.character off` を送るので、`--attach` で起動中のアプリに使っても状態がそろう。
on / off のスクリーンショットは `Build/tmp/anim_character_scenario/on.png` / `off.png` に残す (判定は人)。終わると自分で起動したアプリを
taskkill で止める。`--config Debug` で Debug、`--attach [--pipe NAME]` で起動済みのアプリを使う。

2026-11-24 に Release (exe 9:26、DebugAnimCommands.cpp 9:22 より新しい) で 1 回流して、全 13 項目 OK、終了コード 0 (所要約 1 分)。
on.png には走る Fox が映っていた。Debug では流していない。

## 動作確認

1. `python .claude/scenarios/verify-improve-anim-character-scenario.py` (PBRApp Release が必要)。
   期待する結果: すべての行が OK、最後に PASS、終了コード 0。
2. `python .claude/scenarios/verify-improve-anim-character-scenario.py --config Debug` (PBRApp Debug が必要)。
   期待する結果: 起動直後の ERR timeout を待ってから同じく PASS、終了コード 0。
   `-- <cmd>: ERR timeout, resend n/5` の行が出てもよい (再送で OK になれば合格)。
3. 目で見る: `Build/tmp/anim_character_scenario/<Release|Debug>/on.png` に Fox が映り、同じフォルダの `off.png` と姿勢が違うこと。

## 動作確認の結果 (2026-11-24)

exe は Build/bin/x64/Release と Debug の PBRApp.exe とも 11-24 9:26。

1. Release: `python .claude/scenarios/verify-improve-anim-character-scenario.py` -> 13 項目すべて OK、PASS、終了コード 0、所要 15 秒。合格。
2. Debug: `python .claude/scenarios/verify-improve-anim-character-scenario.py --config Debug` -> FAIL、終了コード 1、所要 34 秒。
   2 回流して 2 回とも同じ結果だった。`pipe ready` は OK になるが、その直後の 4 項目
   (`anim.character status`、`on clip=2 rootmotion=0`、3 秒後の status 2 項目) が `ERR timeout` で NG になる。
   その後の `on clip=2 drive=0` 以降はすべて OK。
   原因の見立て (推測): 待ち合わせ (scenario.py 122-131 行) が OK を 1 回受けただけで抜けている。Debug は起動直後、OK と
   ERR timeout が交互に返る時間帯がある。直し方の候補は、OK が連続して数回 (例えば 3 回) 返るまで待つこと、
   または判定するコマンドが ERR timeout を返したら数回送り直すこと。なお、間に送る `anim.character off` (139 行) の応答は
   判定していないので、これが timeout だったかどうかは出力に出ない。
3. 画像: Debug の 2 回目で `on.png` / `off.png` が上書きされたため、Release の画像は残っていない。Debug の on.png / off.png には
   どちらも Fox が映っているが、姿勢の差は見て分かるほどではなかった。on.png を撮る直前のコマンドは `clip=nosuch`
   (ERR) なので、そのとき動いているのは walk の状態のはず (未確認)。姿勢の違いはユーザーに見てもらう項目として残す。

完了条件 2 を満たさないので status を todo に戻した。

## 対応 2 (2026-11-24)

前回の確認で Debug が FAIL した件を直した (`.claude/scenarios/verify-improve-anim-character-scenario.py`)。

- 待ち合わせは `anim.character status` の OK が 3 回続くまで待つ (`READY_STREAK`)。1 回目の OK で抜けていたのが原因の見立てだった。
- 判定するコマンドも含め、`ERR timeout` が返ったコマンドは最大 5 回送り直す (`TIMEOUT_RETRIES`)。timeout したコマンドはキューに残って
  後で実行される (`DebugCommandQueue.cpp:20-21`) ため、2 回実行されても結果が同じコマンドだけを送り直す。スクリーンショットは送り直さない。
- 最初の `anim.character off` の応答も `OK off` か判定する。
- スクリーンショットは `Build/tmp/anim_character_scenario/<Release|Debug|attach>/` に分け、Release と Debug を続けて流しても上書きしない。

2026-11-24 に流した結果 (exe はどちらも 11-24 9:26): Debug は 14 項目すべて OK、PASS、終了コード 0、39 秒 (送り直しは起きなかった)。
Release も PASS、終了コード 0。Release の on.png / off.png は耳と脚の位置が少し違って見えた (判定は人に残す)。

## 動作確認の結果 (2026-11-24、2 回目)

exe は前回と同じ (Release / Debug とも 11-24 9:26)。

1. Release: `python .claude/scenarios/verify-improve-anim-character-scenario.py` -> pipe ready を含む 14 項目すべて OK、PASS、
   終了コード 0、所要 16 秒。起動したアプリはスクリプトが止めた (`-- stopped pid`)。合格。
2. Debug: `python .claude/scenarios/verify-improve-anim-character-scenario.py --config Debug` -> 14 項目すべて OK、PASS、
   終了コード 0、所要 37 秒。`ERR timeout, resend` の行は出なかった (待ち合わせの 3 回連続 OK で足りた)。合格。
3. 画像: `Build/tmp/anim_character_scenario/Release/` と `Debug/` に on.png / off.png が別々に残り、上書きは起きなかった。
   Release の 2 枚を見ると、どちらにも Fox が映り、耳の開き方と脚の付け根の輪郭がわずかに違う。

ユーザーに確かめてほしいこと: `Build/tmp/anim_character_scenario/Release/on.png` と `off.png` の姿勢の違いが、
アニメーションの有無として十分かどうか (差は小さい。on.png の直前のコマンドは `clip=nosuch` の ERR なので、そのとき動いているのは walk の状態のはず)。
