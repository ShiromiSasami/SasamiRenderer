---
title: "シナリオが PBRApp.settings.ini を書き換えたまま終わる"
status: todo
agent: any
model: 
auto: true
priority: 2
created: 2026-12-06
updated: 2026-12-10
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

## 追記 (2026-12-08、20261030-todo045 の動作確認から)

`area-light-rect-tube.py` (12-08 に追加) も `fresh_session` を使わず、`render.exposure auto off` と `render.gbuffer DirectLighting` を送ったまま終わる。
流したあとの ini には `gBufferDebugView = 19` と `autoExposure = 0` が残る (02:29 の時点の ini にも同じ 2 行があり、実装時の実行で残ったものとみられる。未確認)。
また 12-08 08:19 に、ほかのセッションの `fresh_session` を使うシナリオとこのシナリオが同時に PBRApp Release を起動し、こちらは `OSError: [Errno 22]` で落ちた
(流し直しで PASS)。`fresh_session` を使っていれば「PBRApp is running」で止まり、原因が出力に残る。このシナリオも `fresh_session` へ寄せる対象に含める。

## 追記 (2026-12-08、20260917-todo083 の 30 回目の確認から)

`pso-rhi-effects-fog.py` の PBRApp の段も保存状態に左右される。12-08 19:07 の `PBRApp.scene` は `[directional_light] intensity = 0` で、
雲を見上げる 3 枚がどれも真っ黒 (2931 B) になり「clouds on vs off」が 0 px で NG になった。ini と scene を外して既定の状態で流すと、
今度は自動露出で撮るたびに全体が変わり、ノイズ床が 46 万 px になって fog march / froxel / clouds の 3 項目が NG になった
(`Build/tmp/verify083ad/s3c.txt`、`s3d.txt`)。このシナリオも `fresh_session` に寄せ、起動後に露出 (`render.exposure auto off` → `render.exposure 1`) と
太陽 (`light.dir`、強さ) を自分で決める形にする。完了条件に「`fresh_session` の中で `pso-rhi-effects-fog.py --config Release` が PASS する」を足す。

## 進捗 (2026-12-10)

- `sasami_lib` に `keep_session(app)` / `restore_session(app, final=False)` を足した。`run_wsl` (`launch` と `launch_checked` もここを通る) の
  最初の呼び出しで、`SESSION_FILES` のアプリ (PBRApp だけ) の `PBRApp.scene` / `.settings.ini` / `.gi_probe_cache.bin` を
  `Build/keep/session_backup_PBRApp_*` にコピーし、プロセス終了時 (atexit) に PBRApp の終了を最長 30 秒待ってから戻す。
  起動前に無かったファイルは消す。アプリは今までどおり保存状態から起動する (既定の状態から始めたいときは `fresh_session`)。
  `fresh_session` の中では何もしない。PBRApp が起動前から動いていると (構成を問わず) 退避せず、`--` の行で知らせる (戻すとその PBRApp の保存を上書きするため)。
  コピーが途中で失敗したら、作りかけの退避フォルダは消す。
- `bistro-split-identity.py` の独自の退避 (`SESSION_FILES`) を `lib.restore_session` に置き換えた。各起動の前に戻し、前の PBRApp が残っていれば NG にする。
  起動前の確認も、指定構成の exe ではなく PBRApp 全体を見るようにした。
- `pso-rhi-effects-fog.py` の PBRApp の段を `fresh_session` に入れ、`render.exposure auto off` → `render.exposure 1`、`light.dir 90 45`、`lib.wait_gi_baked` を足した。
  焼き待ちを入れる前は、1 枚目が明るく 2 枚目が暗い (GI の焼き直し中) ため、ノイズ床が 46 万 px で fog の 2 項目が NG だった。
- 自己確認: `fresh-session-selftest.py` に keep_session / restore_session の確認 (ダミーのファイル名) を足した。
  実アプリでの確認用に `session-files-unchanged.py` (別のシナリオを流し、PBRApp が起動して終わったことと、前後でセッションファイルが同じことを判定) を作った。
- ほかのアプリ: リポジトリ直下にセッションファイルを書くのは PBRApp だけ (`Sample/PBRApp/RenderingAppSessionFiles.h`。`RenderingApp.cpp` を含む vcxproj は PBRApp.vcxproj だけ)。
  全アプリが共有する `imgui.ini` は対象にしていない (ユーザーが別に開いているアプリの配置を巻き戻さないため。`editor-stats-overlay.py` は自分の項目を戻している)。
- 残り: `area-light-rect-tube.py` の `fresh_session` 化は 20261209-merge-area-light-rest の段 1 に足した。`render.gbuffer 0` を送る共通処理は入れていない
  (シナリオが残した `gBufferDebugView` は keep_session で戻るため)。`pso-rhi-postprocess.py` の lensflare mode 0 の NG は 20261210-postprocess-lensflare-noise に起票した。

12-10 に流した結果:
- `python -I .claude/scenarios/fresh-session-selftest.py` → 14 行 OK、PASS。
- `python -I .claude/scenarios/session-files-unchanged.py` (中で `pso-rhi-postprocess.py`) → PASS。PBRApp は起動して `render.exposure 1` などを受け、3 ファイルとも前後で同じ。
  中の postprocess は lensflare mode 0 の 1 行だけ NG で FAIL (この変更とは別件)。
- `python -I .claude/scenarios/pso-rhi-effects-fog.py --build --config Release` → 焼き待ちを足したあと PASS (26 行 OK)。
  `session-files-unchanged.py pso-rhi-effects-fog.py --config Release` で 2 回目も PASS、ini は前後で同じ。
- `bistro-split-identity.py` は分割パートが手元に無いため流していない (構文チェックのみ)。

## 動作確認

```verify
python -I .claude/scenarios/fresh-session-selftest.py
python -I .claude/scenarios/session-files-unchanged.py --require-pass pso-rhi-effects-fog.py --config Release
```

- 1 行目: ダミーのファイルで、fresh_session と keep_session / restore_session が設定を戻すことを判定する。1 秒ほど。最終行 PASS、終了コード 0。
- 2 行目: PBRApp / CinemaApp / RayMarchApp の Release を起動する (exe が古ければ NG。そのときは `pso-rhi-effects-fog.py --build --config Release` を先に流す)。
  `OK pso-rhi-effects-fog.py passed (exit 0)` (fresh_session の中で effects-fog が PASS) と、`PBRApp.settings.ini unchanged` などの OK 行が出て、最終行 PASS。約 2 分。
  PBRApp が起動中だと最初の行で NG になるので、閉じてから流す。

目視: なし

## 判断してほしいこと

12-10 のコミット `e060e8f` (Restore PBRApp session files after scenarios through sasami_lib) に、このタスクと関係ない変更が入った。
別の作業がインデックスに載せていた (staged) 変更を、`git add` のあとの `git commit` がまとめて拾ったため。入ったのは次の 2 種類。

- タスク 27 件の書き換え (`.claude/tasks/20261203-*` 〜 `20261207-*`)。
- ソースの移動と削除 15 件。`Source/Renderer/Graphics/*Settings.h` などを `Source/Renderer/Settings/` へ、`ShaderBlobCache.*` を
  `Source/NativeTools/Compile/Shader/` へ移し、`ShaderCompilationServiceDxc.cpp` と `AdHocShaderCompileUtility.*` を消している。
  これらのヘッダーを include するファイルの修正はまだ staged になっていないので、`e060e8f` 単体ではビルドが通らない可能性が高い (未確認)。

作業ツリーの中身は変わっていない。決まりで履歴の書き換えはしないため、そのままにしてある。

### e060e8f に混ざった別作業の変更をどうしますか
- [ ] `git reset --soft HEAD~1` で取り消し、このタスクの 8 ファイルだけをコミットし直す (別作業の変更は staged のまま元に戻る)
- [x] このままにする (別作業のコミットで include の修正が後から入る前提)
- [ ] 今は進めない

## 回答 (2026-12-10 16:48、Work Hub から)

- e060e8f に混ざった別作業の変更をどうしますか: このままにする (別作業のコミットで include の修正が後から入る前提)

jjでのbookmar管理のため分離できるはず
