---
title: "Vulkan 検証シナリオでアプリが taskkill で閉じず、VUID 集計が空になるのを直す"
status: done
agent: claude
model: 
auto: true
priority: 3
created: 2026-11-24
updated: 2026-11-24
source: 20261122-vulkan-white-dummy-helper-placement の動作確認 (2026-11-24)
---

`.claude/scenarios/20261122-vulkan-white-dummy-helper-placement.py --launch` を流すと、判定は PASS になる。
ただし CrowdApp / PBRApp (Release_Vulkan, -Headless -VulkanValidation) は taskkill (/F なし) の後も 30 秒以上動き続け、
シナリオが終わってもプロセスが残っていた。そのとき `-- <App> validation summary` の下は空だった。
vvl-summary.ps1 は最低でも `total=` を出すので、ログを読めずに stderr へ失敗が出たと推測している (stderr は表示していない。未確認)。
`Build/bin/x64/Release/Vulkan/CrowdApp.exe.log` には `[Exit]` 行がなかったので、WM_CLOSE が届いていない可能性がある。

## やること

- -Headless の Vulkan アプリに taskkill (/F なし) を送ったとき、`<exe>.log` に `[Exit] WM_CLOSE received` が出るかを調べる。
  出ないときは閉じ方を直す。例えば debug pipe の終了コマンドや、ウィンドウへの WM_CLOSE の送り方を見直す。
- シナリオで、閉じられなかったときは FAIL か警告として表示し、最後に Stop-Process で止めて、プロセスを残さないようにする。
- vvl-summary.ps1 の stderr と終了コードも表示し、集計が空になった理由が出力から分かるようにする。
- 同じ閉じ方をしている `verify-improve-vulkan-validation-launch.py` も確かめる。

## 完了条件

- `--launch` を流した後に CrowdApp / PBRApp のプロセスが残っていない。
- 各アプリの集計に `total=` の行が出る。
- 閉じ方 (taskkill で閉じたか、強制終了したか) が出力に出る。

## 作業メモ (2026-11-24)

- 原因 (閉じない): -Headless では `ApplicationCore.cpp:856` が `ShowWindow(m_hwnd, SW_HIDE)` で窓を隠す。
  taskkill (/F なし) は見える窓のないプロセスへ WM_CLOSE を送れないので、アプリは閉じなかった (推測。taskkill の失敗文言は見ていない)。
- 原因 (集計が空): vvl-summary.ps1 の `File.ReadLines` は FileShare.Read で開くため、検証レイヤーが書き込み用に
  開いたままのログを読むと共有違反になる (推測。アプリが残っていたときの stderr は見ていない)。
- 追加: `Tools/Debug/close-app.ps1 -ExePath <exe> | -ProcessId <id> [-TimeoutSec 30]`。EnumWindows で隠れた窓も探し、
  クラス名 "Sasami Engine App Window" の窓へ WM_CLOSE を PostMessage し、閉じなければ Stop-Process -Force。
  1 プロセス 1 行で `close pid= method=wm_close|forced|gone windows= ms=` を出す。終了コード 0 / 2 (強制終了) / 1 (残った)。
- vvl-summary.ps1 は FileShare.ReadWrite の FileStream で読む。
- シナリオ 2 本 (`20261122-vulkan-white-dummy-helper-placement.py`、`verify-improve-vulkan-validation-launch.py`) は
  close-app.ps1 で閉じ、`closed through WM_CLOSE (not forced)` と `no process left` を判定し、vvl-summary の exit= と stderr を表示して
  `total=` を判定する。
- AGENTS.md の Vulkan validation の節に close-app.ps1 を追記した。

## 動作確認

```
python .claude/scenarios/verify-improve-vulkan-validation-launch.py --launch
python .claude/scenarios/20261122-vulkan-white-dummy-helper-placement.py --launch
```

期待する結果: どちらも終了コード 0 で最後の行が `PASS`。出力に `-- close pid=... method=wm_close` があり、
`no process left` が OK、集計に `total=` の行が出る。アプリのログ (`Build/bin/x64/Release/Vulkan/<App>.exe.log`) には
`[Exit] WM_CLOSE received` と `[Exit] main loop ended: first reason="WM_CLOSE received ...` が出る。

2026-11-24 の実行 (validation-launch --launch): PASS。`close pid=41892 method=wm_close windows=1 ms=158`、
集計 `2 Error VUID-VkGraphicsPipelineCreateInfo-Input-07904` / `1 Error VUID-VkMappedMemoryRange-size-01390` / `total=3 ids=2`。
2026-11-24 の実行 (white-dummy --launch): PASS、終了コード 0。CrowdApp `method=wm_close ms=161` (total=2 ids=1)、
PBRApp `method=wm_close ms=875` (total=3 ids=2)。どちらもプロセスは残らなかった。

## 動作確認の結果

2026-11-24 に別セッションで確認した。完了条件はすべて満たしていたので done にした。

- `python .claude/scenarios/verify-improve-vulkan-validation-launch.py --launch`: 終了コード 0、最後の行 `PASS`。
  `-- close pid=33232 method=wm_close windows=1 ms=158`、`closed through WM_CLOSE (not forced)` と `no process left` が OK。
  集計は exit=0 で `2 Error VUID-VkGraphicsPipelineCreateInfo-Input-07904` / `1 Error VUID-VkMappedMemoryRange-size-01390` / `total=3 ids=2`。
- `python .claude/scenarios/20261122-vulkan-white-dummy-helper-placement.py --launch`: 終了コード 0、最後の行 `PASS`。
  CrowdApp `method=wm_close ms=155`、PBRApp `method=wm_close ms=872`。どちらも not forced と no process left が OK、
  集計は exit=0 で `total=3 ids=2`。
- 2 本を流した後に `Get-Process CrowdApp,PBRApp` を実行し、何も返らなかった (プロセスは残っていない)。
- `Build/bin/x64/Release/Vulkan/CrowdApp.exe.log:33` と `PBRApp.exe.log:41` に `[Exit] t=... WM_CLOSE received (posted ...)`、
  CrowdApp.exe.log:36 と PBRApp.exe.log:44 に `[Exit] main loop ended: first reason="WM_CLOSE received ...` が出ていた。
