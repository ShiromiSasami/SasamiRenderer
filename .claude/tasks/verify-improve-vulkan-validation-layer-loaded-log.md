---
title: "Vulkan 検証レイヤーが読み込まれたことをアプリログで確かめられるようにする"
status: done
agent: claude
model: 
auto: true
priority: 3
created: 2026-11-24
updated: 2026-11-24
source: 20261124-vulkan-validation-flush-vertex-input の動作確認 (2026-11-24)
---

07904 / 01390 / 01389 を直した後、CrowdApp と PBRApp の Release_Vulkan の検証ログ (run-wsl.ps1 -VulkanValidation) は 0 バイトになる。
0 バイトのログは「メッセージが出なかった」と「レイヤーが読み込まれず何も書かれなかった」を区別できない。
`Build/bin/x64/Release/Vulkan/*.log` を `validation|VK_LAYER` で検索しても 1 行もなく、アプリ側からも区別できなかった。

## やること

- Vulkan のインスタンス作成時に、有効になったインスタンスレイヤー名 (VK_LAYER_KHRONOS_validation を含むか) と
  debug utils messenger を作ったかを exe.log に 1 行書く (例: `[Vulkan] instance layers: VK_LAYER_KHRONOS_validation messenger=1`)。
- Vulkan の 3 本のシナリオ (`20261124-vulkan-validation-flush-vertex-input.py`、`20261122-vulkan-white-dummy-helper-placement.py`、
  `verify-improve-vulkan-validation-launch.py`) で、その行に VK_LAYER_KHRONOS_validation が出ていることを判定に足す。

## 完了条件

- -VulkanValidation 付きで起動した CrowdApp / PBRApp の exe.log にレイヤー名の行が出て、付けずに起動したときは出ない (または layers: none)。
- 3 本のシナリオが --launch で PASS し、レイヤー行の判定が OK として表示される。

## 実装 (2026-11-24)

- `VulkanGraphicsDeviceSetup.cpp` の `LogInstanceLayers()` を vkCreateInstance の成功後に呼ぶ。この関数は exe.log に
  `[Vulkan] instance layers: <有効なレイヤー|none>[ missing=<見つからない要求>] validationDll=0|1 messenger=0` を 1 行書く。
  有効なレイヤーは VK_INSTANCE_LAYERS の要求を vkEnumerateInstanceLayerProperties と突き合わせて決め、validationDll には
  GetModuleHandleW(VkLayer_khronos_validation.dll) の結果を書く。アプリは debug utils messenger を作らないので messenger=0 は固定になる。
- 3 本のシナリオにレイヤー行の判定を足した。verify-improve-vulkan-validation-launch.py は -VulkanValidation なしでも 1 回起動し、
  `layers: none` と validationDll=0 になることも確かめる。
- AGENTS.md の Vulkan validation の段落に行の形式を書いた。

## 動作確認

1. `Tools/Build/build-app.ps1 -App CrowdApp -Configuration Release_Vulkan` と、同じ手順の `-App PBRApp` でビルドする。
2. `python .claude/scenarios/verify-improve-vulkan-validation-launch.py --launch` を流す。終了コード 0 で PASS になり、次の 2 行が出ることを確かめる。
   - `-- launch [Vulkan] instance layers: VK_LAYER_KHRONOS_validation validationDll=1 messenger=0`
   - `-- launch without validation [Vulkan] instance layers: none validationDll=0 messenger=0`
3. `python .claude/scenarios/20261122-vulkan-white-dummy-helper-placement.py --launch` と
   `python .claude/scenarios/20261124-vulkan-validation-flush-vertex-input.py --launch` を流す。
   どちらも PASS になり、CrowdApp と PBRApp の両方で `validation layer loaded (instance layers line)` が OK になることを確かめる。
4. 期待する結果: `Build/bin/x64/Release/Vulkan/<App>.exe.log` に上の行が 1 行ある。

2026-11-24 に実装したセッションで 1〜3 を一度流し、すべて PASS した (ビルドは CrowdApp 19.5 秒、PBRApp 13.2 秒)。
その後、判定を「`layers:` の直後にレイヤー名がある」形に絞った (`missing=` の後の名前に一致しないようにするため)。
絞った後に 3 本を --launch で流し直し、3 本とも PASS した。どの起動も method=wm_close で終わり、検証ログは空だった。
PBRApp を -VulkanValidation なしで起動する確認はしていない (CrowdApp だけで `none` の行を確かめた)。

## 動作確認の結果

2026-11-24 に確認し、完了条件をすべて満たした。

- ビルド: `build-app.ps1 -App CrowdApp|PBRApp -Configuration Release_Vulkan` はどちらも OK (差分なしで 1.4 秒 / 1.5 秒)。
- `python .claude/scenarios/verify-improve-vulkan-validation-launch.py --launch`: 終了コード 0、PASS (約 46 秒)。
  `-- launch [Vulkan] instance layers: VK_LAYER_KHRONOS_validation validationDll=1 messenger=0` と
  `-- launch without validation [Vulkan] instance layers: none validationDll=0 messenger=0` の 2 行が出た。両方の起動とも method=wm_close で閉じた。
- `python .claude/scenarios/20261122-vulkan-white-dummy-helper-placement.py --launch`: 終了コード 0、PASS (約 46 秒)。
  CrowdApp と PBRApp の両方で `validation layer loaded (instance layers line)` が OK。
- `python .claude/scenarios/20261124-vulkan-validation-flush-vertex-input.py --launch`: 終了コード 0、PASS (約 46 秒)。
  CrowdApp と PBRApp の両方でレイヤー行が OK、01390 / 01389 も出ていない。
- 実装時に残っていた PBRApp の検証レイヤーなし起動も手で確かめた。`run-wsl.ps1 -App PBRApp -Configuration Release_Vulkan -Headless` で起動し、
  20 秒後の `Build/bin/x64/Release/Vulkan/PBRApp.exe.log` (この起動で更新済み) に `[Vulkan] instance layers: none validationDll=0 messenger=0` が 1 行あった。
  close-app.ps1 で method=wm_close で閉じた。
