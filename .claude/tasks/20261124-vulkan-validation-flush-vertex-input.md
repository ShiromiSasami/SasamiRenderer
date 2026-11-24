---
title: "Vulkan 検証レイヤーが出す flush サイズと頂点入力の 3 件のエラーを直す"
status: verify
agent: any
model: 
auto: false
priority: 4
created: 2026-11-24
updated: 2026-11-24
source: 20261122-vulkan-sky-dummy-dedup の動作確認 (2026-11-24)
---

Release_Vulkan の PBRApp と CrowdApp を Khronos 検証レイヤー (SDK 1.4.328.1) 付きで起動すると、次の 3 件が出る。
ログは Build/tmp/verify_vksky/vvl.txt と Build/tmp/verify_vksky/crowd/vvl.txt にある。

- VUID-VkMappedMemoryRange-size-01390 (1 件): vkFlushMappedMemoryRanges の size 7596 が nonCoherentAtomSize 64 の倍数でない。
  メモリサイズは 7600。flush の size を atom の倍数に切り上げるか、VK_WHOLE_SIZE にする必要がある。
- VUID-VkGraphicsPipelineCreateInfo-Input-07904 (2 件): 頂点シェーダーが Location 2 と 3 を入力に持つのに、
  パイプラインの頂点属性にその Location がない。同じ VkShaderModule。

## 対応 (2026-11-24)

- 01390: ImGui の Vulkan バックエンドがフォントなどのテクスチャを上げるときの flush だった
  (`Libraries/imgui-master/backends/imgui_impl_vulkan.cpp` ImGui_ImplVulkan_UpdateTexture)。flush の size を VK_WHOLE_SIZE にした。
  そのままだと map の範囲 (upload_size 7596) がメモリの末尾 (7600) で終わらず VUID-VkMappedMemoryRange-size-01389 が出たので、
  vkMapMemory も VK_WHOLE_SIZE にした。変えた 2 行には `// SASAMI:` の注記がある (ImGui を更新するときに引き継ぐ)。
- 07904: スキン付き AO プリパス (`VulkanAmbientOcclusionPipelines.cpp`) が JOINTS_0 / WEIGHTS_0 を Location 4/5 で渡していた。
  `NativeAoPrepassSkinned.hlsl` の VSInput は POSITION, NORMAL, JOINTS_0, WEIGHTS_0 の順で、DXC は vk::location がなければ
  宣言順に 0 から振るので、シェーダー側は 2/3。属性の Location を 2/3 にした (オフセット 48 / 52 は変えていない)。
- 修正前のスキン付き AO プリパスは JOINTS/WEIGHTS を受け取っていなかった。見た目の違い (スキンメッシュの AO) は確かめていない。

## 動作確認

1. `Tools/Build/build-app.ps1 -App CrowdApp -Configuration Release_Vulkan` と同じく PBRApp をビルドする。
2. `python .claude/scenarios/20261124-vulkan-validation-flush-vertex-input.py --launch` (約 1 分)。
   期待する結果: 最後が PASS。両アプリで 01390 / 01389 / 07904 が 0 件、プロセスは method=wm_close で閉じて残らない。
   2026-11-24 の実行では両アプリとも検証ログが 0 バイトだった (他の VUID もなし)。
3. 手で見る場合は `run-wsl.ps1 -App PBRApp -Configuration Release_Vulkan -Headless -VulkanValidation -ValidationLog <path>` で起動し、
   `close-app.ps1 -ExePath <exe>` で閉じてから `vvl-summary.ps1 -Path <path>` で集計する。

検証ログが 0 バイトになったので、ログが空なら NG にしていた `20261122-vulkan-white-dummy-helper-placement.py` と
`verify-improve-vulkan-validation-launch.py` を、起動前に古いログを消し、ログがあれば OK とする形に直した (両方 --launch で PASS)。
0 バイトのログは「メッセージが出なかった」と「書き出されなかった」を区別できないので、新規シナリオには run-wsl の
`validation log:` 出力、close-app の method=wm_close、アプリログが今回書かれたことの 3 判定を足した (再実行で PASS)。
imgui_impl_vulkan.cpp を書き換えたことは README.md の SDLCheck の段落にも書いた (README は他の未コミット変更と同じファイルなのでコミットしていない)。
