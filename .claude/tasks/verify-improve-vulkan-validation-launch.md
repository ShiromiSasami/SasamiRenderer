---
title: "Vulkan を検証レイヤー付きで起動する手段を run-wsl.ps1 かシナリオに用意する"
status: done
agent: claude
model: 
auto: true
priority: 3
created: 2026-11-24
updated: 2026-11-24
source: 20261122-vulkan-sky-dummy-dedup の動作確認 (2026-11-24)
---

Vulkan の動作確認で検証レイヤーを有効にする手段がない。run-wsl.ps1 には -Dx11DebugLayer はあるが、Vulkan 用のスイッチがない。
run-wsl.ps1 は Win32_Process.Create で起動するので、呼び出し側の環境変数も渡らない。
そのため 2026-11-24 の確認では、PowerShell の Start-Process で exe を直接起動し、VK_* の環境変数を付けた。

やること

- run-wsl.ps1 に `-VulkanValidation [-ValidationLog <path>]` を足す。-Dx11DebugLayer と同じように、`set VK_INSTANCE_LAYERS=...&&` などを cmd に渡す。
  付ける変数は VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation、VK_KHRONOS_VALIDATION_LOG_FILENAME、
  VK_KHRONOS_VALIDATION_DEBUG_ACTION=VK_DBG_LAYER_ACTION_LOG_MSG、VK_KHRONOS_VALIDATION_REPORT_FLAGS=error,warn。
- できれば、vvl.txt を VUID ごとに数えて出すスクリプトかシナリオも足す。
- AGENTS.md の起動手順に 1 行足す。

## 実装 (2026-11-24)

- `Tools/Debug/run-wsl.ps1`: `-VulkanValidation [-ValidationLog <path>]` を追加した。4 つの VK_* 変数を `set ...&&` で cmd に渡す
  (ログのパスは `set "NAME=値"` で空白入りでも切れない)。既定のログは `Build\tmp\vvl\<App>_<日時>.txt` で、起動後にパスを表示する。
  既存のログは起動前に消す。Release_Vulkan 以外で付けると警告を出す。`-PrintCommand` で cmd の行を表示するだけにもできる
  (exe が無くても動く。シナリオ用)。作業前から未コミットだった `-Pipe` もこのファイルの変更として一緒にコミットした。
- `Tools/Debug/vvl-summary.ps1 -Path <log>`: `Validation Error: [ VUID-... ]` の見出し行を重大度と ID ごとに数え、多い順に
  `<件数> <重大度> <ID>` と `total= ids=` を出す。Build/tmp/verify_vksky/crowd/vvl.txt では 07904 が 2 件、01390 が 1 件だった。
- AGENTS.md の起動手順に 1 段落足した (AGENTS.md は .gitignore 対象なのでコミットには入らない)。
- シナリオ `.claude/scenarios/verify-improve-vulkan-validation-launch.py`。起動なしの判定 (コマンド行と集計) はこのセッションで流して PASS。
  `--launch` の実起動は流していない。

## 動作確認

1. `python .claude/scenarios/verify-improve-vulkan-validation-launch.py --launch` を流す。期待する結果: 終了コード 0、最後の行が `PASS`。
   `--launch` は Build/bin/x64/Release/Vulkan/CrowdApp.exe を使う (無ければ先に `Tools/Debug/build-app.ps1 -App CrowdApp -Configuration Release_Vulkan`)。
   CrowdApp を -Headless -VulkanValidation で起動し、20 秒後に taskkill (/F なし) で閉じ、`Build/tmp/vvl/scenario_crowd.txt` が
   空でないことを確かめて vvl-summary.ps1 の集計を表示する。ほかの CrowdApp を開いていると一緒に閉じるので、先に閉じておく。
2. 目で見る点: 集計に出る VUID が、2026-11-24 に Start-Process で取った Build/tmp/verify_vksky/crowd/vvl.txt と同じ種類か
   (07904 と 01390)。taskkill で閉じてもログが 0 バイトのままなら、閉じ方 (WM_CLOSE が届いているか、`<exe>.log` の `[Exit]` 行) を調べる。

## 動作確認の結果 (2026-11-24)

- `python .claude/scenarios/verify-improve-vulkan-validation-launch.py --launch` を流した。終了コード 0、最後の行は `PASS`、約 23 秒かかった。
  exe は Build/bin/x64/Release/Vulkan/CrowdApp.exe (2026-11-24 8:56)。起動前に CrowdApp は動いていなかった。
- 起動なしの判定はすべて OK。4 つの VK_* 変数と SASAMI_HEADLESS が cmd の行に入り、空白入りのログパスは `set "NAME=値"` の形だった。
  -PrintCommand ではログのフォルダを作らず、-VulkanValidation を付けなければ VK_ 変数は入らない。
- 実起動では、run-wsl.ps1 の起動、アプリの起動、検証ログの書き出しがいずれも OK。`Build/tmp/vvl/scenario_crowd.txt` は 2613 バイトだった。
- 集計は `2 Error VUID-VkGraphicsPipelineCreateInfo-Input-07904` / `1 Error VUID-VkMappedMemoryRange-size-01390` / `total=3 ids=2`。
  2026-11-24 に Start-Process で取った vvl.txt と同じ種類と件数だった。
- シナリオの後に CrowdApp のプロセスは残っていなかった。`CrowdApp.exe.log` からは `[Exit]` 行を見つけられなかったが (ログの置き場所が違う可能性あり。未確認)、完了条件には含まれない。
