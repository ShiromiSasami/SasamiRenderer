---
title: "Vulkan の VulkanGraphicsDeviceUtils と VulkanGraphicsDevice_Utils の重複を整理する"
status: done
agent: claude
model: claude-opus-5-5
auto: false
priority: 3
created: 2026-12-01
updated: 2026-12-01
source: ターミナル 2026-12-01
---

2026-12-01、フォルダ分けの計画を立てる途中で見つけた。`Source/Renderer/Backends/Vulkan/` に `VulkanGraphicsDeviceUtils` と `VulkanGraphicsDevice_Utils` の 2 つがある。

## やること
- 2 つの役割を調べ、1 つにまとめるか、名前で区別できるようにする。命名規則では下線は使わない。

## 完了条件
- Release_Vulkan でビルドでき、Vulkan で起動したときに検証レイヤーのメッセージが増えていないこと。

## 調べたこと (2026-12-01)
- `VulkanGraphicsDeviceUtils.h` (338 行) は Vulkan デバイスの共通ヘルパーで、Vulkan の .cpp 12 本が include し、`SasamiRenderer.vcxproj` と `.filters` に載っている。
- `VulkanGraphicsDevice_Utils.h` は 4 行で、中身は `namespace SasamiEngine { using namespace Renderer; }` だけだった。どの .h / .cpp からも include されず、どの vcxproj にも載っていなかった (Source / Sample / ルートの vcxproj を grep して 0 件)。同じ指示は各ヘッダーが自分で持っている。
- 重複ではなく取り残されたファイルと判断し、`VulkanGraphicsDevice_Utils.h` を消した。作業ツリーでは他の作業が名前空間の置き換え (Render → Renderer) をこのファイルにも当てていたが、ファイルごと消すのでその変更は不要になる。

## 動作確認
1. `python -I .claude/scenarios/20261201-vulkan-utils-duplicate.py` が終了コード 0 (ファイルが消えていて、参照が 0 件)。実装時に一度流して PASS。
2. `python -I .claude/scenarios/20261129-feature-namespaces.py --configs Release_Vulkan --apps PBRApp,CrowdApp` が終了コード 0 (Release_Vulkan のビルド)。消したファイルはどの vcxproj にも載っていないので、ビルド結果は変わらない見込み。実装時には流していない。
3. `python -I .claude/scenarios/20261124-vulkan-validation-flush-vertex-input.py --launch` が終了コード 0 (CrowdApp / PBRApp を Release_Vulkan と検証レイヤーで起動し、検証ログに新しい VUID が出ない)。実装時には流していない。

## 動作確認の結果 (2026-12-01)
1. `python -I .claude/scenarios/20261201-vulkan-utils-duplicate.py`: 終了コード 0。`VulkanGraphicsDevice_Utils.h` は消えていて、`VulkanGraphicsDeviceUtils.h` は残り、参照は 0 件。
2. `python -I .claude/scenarios/20261129-feature-namespaces.py --configs Release_Vulkan --apps PBRApp,CrowdApp`: 終了コード 0。レイヤー依存チェックと名前空間の確認が通り、PBRApp (90 秒) と CrowdApp (38 秒) の Release_Vulkan ビルドが成功した。
3. `python -I .claude/scenarios/20261124-vulkan-validation-flush-vertex-input.py --launch`: 終了コード 0。CrowdApp / PBRApp とも exe.log に `instance layers: VK_LAYER_KHRONOS_validation validationDll=1` が出て検証レイヤーが読み込まれ、検証ログは 0 バイトで VUID は増えていない。どちらも WM_CLOSE で閉じ、プロセスは残っていない。

完了条件をすべて満たしたので done にした。
