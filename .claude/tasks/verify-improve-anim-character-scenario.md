---
title: "anim.character の確認手順をシナリオにして、pipe の応答を自動で判定する"
status: verify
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
3. 目で見る: `Build/tmp/anim_character_scenario/on.png` に Fox が映り、`off.png` と姿勢が違うこと。
