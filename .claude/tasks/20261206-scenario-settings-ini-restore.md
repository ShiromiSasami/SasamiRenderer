---
title: "シナリオが PBRApp.settings.ini を書き換えたまま終わる"
status: todo
agent: any
model: 
auto: true
priority: 2
created: 2026-12-06
updated: 2026-12-06
source: "2026-12-06 20261022-todo055 の調査で発見"
---

## 背景

PBRApp は終了時に、そのときの設定を `PBRApp.settings.ini` (リポジトリ直下、git 管理外) に保存する。
シナリオが pipe で設定を変えると、その値がユーザーの ini に残る。

- `.claude/scenarios/pso-rhi-postprocess.py` (83 行、103 行) と `lensflare-raytraced-launch.py` (76 行) は `render.exposure 1` を送る。
  12/03 以降、PBRApp の露出が 1 になり回廊が約半分の明るさになったのはこれが原因と見ている (20261022-todo055)。
- todo055 の調査でも、`render.gbuffer Albedo` と `render.gi on` を送ったあとに閉じると、ini に `gBufferDebugView = 1` と `[gi] baked = 1` が残った。
- `bistro-split-identity.py` は起動前に ini と `PBRApp.scene` を退避して終わりに戻している (`SESSION_FILES`、154〜190 行)。ほかのシナリオにはこの処理が無い。

## やること

- `sasami_lib.launch` / `lib.close` の周りか共通の仕組みで、起動前に ini (と必要なら `PBRApp.scene`) を退避し、終了後に戻す。
  `bistro-split-identity.py` の処理を共通部品に移して両方から使う。
- PBRApp 以外のアプリ (`<App>.settings.ini`) も同じ問題がないかを確かめる。

## 完了条件

- 既存の PBRApp シナリオ (例 `pso-rhi-postprocess.py`) を流す前後で `PBRApp.settings.ini` の中身が変わらない。
- 自己確認のシナリオで、設定を変えて閉じても ini が戻ることを判定する。

## 追記 (2026-12-06、20261022-todo055 の動作確認から)

todo055 で PBRApp は自動露出が既定でオンになり、`autoExposure` も ini に保存されるようになった。
そのため `render.exposure auto off` を送って戻さないシナリオ (`shadow-pcss.py`、`fireworks-gi-lights.py`、`gi-bake-punctual-lights.py`、
`gi-bake-while-disabled.py`、`gi-probe-relocation.py`、`gi-probe-normal-bias.py`、`gi-probe-classify-open-sky.py`、`gi-probe-sparse.py`、
`20261102-todo228.py`) を流すと、ユーザーの ini に `autoExposure = 0` が残り、既定の自動露出が効かなくなる。
12-06 13:21 の時点で、リポジトリ直下の `PBRApp.settings.ini` は既に `autoExposure = 0` になっていた (どのシナリオかは未確認)。
共通の退避と復元が入れば、これも一緒に直る。

## 追記 (2026-12-06、20261103-todo233 の動作確認から)

12-06 14:10 の時点で、`PBRApp.settings.ini` に `gBufferDebugView = 6` (Shadow ビュー) が残っていた。ビューを指定しないシナリオ
(`vsm-layered.py` など) はこのビューを撮り、PNG がほぼ黒く (約 12〜25 KB) なる。todo165 と todo083 の確認で見た「黒い画面」も同じ原因の可能性が高い (未確認)。
ini から `gBufferDebugView` の行を除くと正常な Sponza が撮れた。退避と復元に加え、PBRApp を撮るシナリオが起動直後に `render.gbuffer 0` を送る共通の処理
(`sasami_lib` に 1 つ) があると、ユーザーの ini の状態に左右されなくなる。

## 追記 (2026-12-06、20260917-todo083 から)

`sasami_lib.fresh_session(app)` を足した (with 文)。`PBRApp.scene` / `.settings.ini` / `.gi_probe_cache.bin` を `Build/keep/session_backup_<app>_<pid>/` へ移して
既定の状態で起動させ、抜けるときに戻す (アプリが書いたファイルは捨てる)。アプリが起動中なら RuntimeError で止める。今は `pso-rhi-contact-shadow.py` だけが使う。
既定の状態は自動露出オン・太陽が真下 (`light.dir` → pitch 89) なので、移す先のシナリオは露出とライトを自分で決める必要がある
(contact-shadow は自動露出のままだと 2 枚の差が全画素になった)。`bistro-split-identity.py` や `gi-probe-*` の退避処理を寄せるときに使える。
