---
title: [レビュー] Dx12 / Vulkan のデバイスとエンコーダの相互依存 (2 件)
status: done
agent: claude
model: claude-opus-5-5
auto: true
priority: 3
created: 2026-12-03
updated: 2026-12-04
source: レビュータスクの束ね直し (判断、2026-12-03)
review_nodes: cpp:SasamiEngine::Renderer::Backends::DirectX12::Dx12GraphicsDevice, cpp:SasamiEngine::Renderer::Backends::DirectX12::Dx12RhiCommandEncoder, cpp:SasamiEngine::Renderer::Backends::Vulkan::VulkanGraphicsDevice, cpp:SasamiEngine::Renderer::Backends::Vulkan::VulkanRhiCommandEncoder
review_findings: f.claude.3, f.claude.4
---

## 背景

Dx12 と Vulkan で同じ形の循環。直し方を 1 つ決めて、両方のバックエンドに当てる。

元のタスクごとに、結果 (直した / 誤検知 / 見送り) と理由を本文に書く。

## 元のタスク: `20261201-dx12graphicsdevice.md` — [レビュー] Dx12 デバイスとエンコーダの相互依存

### 背景

Dx12 デバイスとエンコーダの相互依存

Dx12GraphicsDevice と Dx12RhiCommandEncoder が互いに依存している。同一バックエンド内の密結合。

(指摘の種類: cycle、重さ: 低)

### 対象のクラス

- `Dx12GraphicsDevice` (セグメント: RHI・バックエンド / 役割: DX12 バックエンドのデバイス実装) — Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.h:13
- `Dx12RhiCommandEncoder` (セグメント: RHI・バックエンド / 役割: DX12 用コマンドエンコーダ) — Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.cpp:19

### 関係する指摘

- [低] Dx12 デバイスとエンコーダの相互依存 — Dx12GraphicsDevice と Dx12RhiCommandEncoder が互いに依存している。同一バックエンド内の密結合。

### やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

### セグメントの決まり

- RHI・バックエンド (seg.rhi): GraphicsDevice/RhiDevice の抽象と DX12/DX11/Vulkan/OpenGL 各バックエンド実装、コマンドエンコーダ、ディスクリプタ、スワップチェーン。 依存してよい先 = 基盤ユーティリティ, DXC シェーダコンパイラ API

### 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 元のタスク: `20261201-vulkangraphicsdevice.md` — [レビュー] Vulkan デバイスとエンコーダの相互依存

### 背景

Vulkan デバイスとエンコーダの相互依存

VulkanGraphicsDevice と VulkanRhiCommandEncoder が互いに依存している。Dx12 と同じ構造。

(指摘の種類: cycle、重さ: 低)

### 対象のクラス

- `VulkanGraphicsDevice` (セグメント: RHI・バックエンド / 役割: Vulkan バックエンドのデバイス実装) — Source/Renderer/Backends/Vulkan/VulkanGraphicsDevice.h:19
- `VulkanRhiCommandEncoder` (セグメント: RHI・バックエンド / 役割: Vulkan 用コマンドエンコーダ) — Source/Renderer/Backends/Vulkan/VulkanGraphicsDeviceCommandEncoder.cpp:53

### 関係する指摘

- [低] Vulkan デバイスとエンコーダの相互依存 — VulkanGraphicsDevice と VulkanRhiCommandEncoder が互いに依存している。Dx12 と同じ構造。

### やること

- 背景のコメントに沿って直す。下のセグメントの決まりから外れる依存を作らない。

### セグメントの決まり

- RHI・バックエンド (seg.rhi): GraphicsDevice/RhiDevice の抽象と DX12/DX11/Vulkan/OpenGL 各バックエンド実装、コマンドエンコーダ、ディスクリプタ、スワップチェーン。 依存してよい先 = 基盤ユーティリティ, DXC シェーダコンパイラ API

### 完了条件

- 上の関係が、コメントの意図どおりに変わっている (変えたファイルと行を本文に書く)。
- ビルドが通る。
- Work Hub のレビュー地図で「構造を読む」をやり直すと、該当の線が変わっている。

## 進めた結果 (2026-12-04)

直し方は「エンコーダはデバイスの具象クラスを呼ばず、基底の IRHIDevice だけを通す」に決めた。地図が循環に数えるのは
エンコーダからデバイスへの call の線で (`D:/AI/work-hub/codemap/graph.py:15` の CYCLE_KINDS。ref / typeref / include は数えない)、
Dx11 と OpenGL のエンコーダはデバイスのメソッドを呼ばないので循環に出ていない。

### `20261201-dx12graphicsdevice.md` (Dx12): 直した

- `Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.cpp:22` のコンストラクタ引数と `:370` のメンバ `m_device` を
  `Dx12GraphicsDevice&` から `IRHIDevice&` に変えた。エンコーダが呼ぶ CreateCommandAllocator / CreateCommandList /
  GetD3D12CompatibilityResource / GetD3D12CompatibilityPipelineState / GetDx12DrawIndexedCommandSignature は、どれも
  IRHIDevice の仮想関数の override (`Dx12GraphicsDevice.h:91-124`) なので、呼ぶ中身は変わらない。
- 組み直した地図では Dx12RhiCommandEncoder の call の線の行き先が IRHIDevice になり、Dx12 の循環の指摘が消えた
  (`.claude/scenarios/review-map-device-encoder-cycle.py` で確認)。デバイスからエンコーダへの create / cast の線は残る (作る側と
  提出する側なので正しい向き)。
- `build-app.ps1 -App PBRApp -Configuration Release` が通った (28 秒、Release の Dx12GraphicsDevice.obj が作り直された)。

### `20261201-vulkangraphicsdevice.md` (Vulkan): 直した (2026-12-04、回答どおり 2 つの呼び出しだけを外に出した)

VulkanRhiCommandEncoder は friend でデバイスの private メンバーを 51 か所で直接読む
(`VulkanGraphicsDeviceCommandEncoder.cpp` の m_device.m_device / m_commandPool / m_rhiDescriptorPool ほか、`VulkanGraphicsDevice.h` の friend)。
循環の線は RecordTraceRays と EnsureRhiDescriptorPool の 2 つの呼び出しだけから出ていたので、その 2 つを外した。

- RecordTraceRays をデバイスのメンバー関数から、vkCmdTraceRaysKHR の関数ポインタを第 1 引数に取る inline 自由関数にした
  (`Source/Renderer/Backends/Vulkan/VulkanGraphicsDeviceUtils.h:336`)。宣言 (`VulkanGraphicsDevice.h` の旧 :544-554) と
  定義 (`VulkanGraphicsDeviceRayTracing.cpp` の旧 :312-330) を消し、エンコーダの DispatchRays (`VulkanGraphicsDeviceCommandEncoder.cpp:118`) と
  RT スモークテスト (`VulkanGraphicsDeviceRayTracing.cpp:658`) が `m_pfnCmdTraceRays` を渡して呼ぶ。
- ディスクリプタプールの確保を、BindDescriptors の中 (`VulkanGraphicsDeviceCommandEncoder.cpp:632`) から CreateCommandEncoder の
  エンコーダを作る前 (`:768-770`) に移した。BindDescriptors はプールが無ければ false を返す (確保に失敗したときの結果は前と同じで、
  再試行のきっかけが「バインドのたび」から「エンコーダを作るたび」に変わる)。
- friend で private を読む結合 (ref の線) は残る。地図は ref を循環に数えないので指摘は消える。
- `build-app.ps1 -App PBRApp -Configuration Release_Vulkan` が通った (93 秒、VulkanGraphicsDeviceRayTracing.obj と
  VulkanGraphicsDeviceCommandEncoder.obj が作り直された)。`.claude/scenarios/review-map-device-encoder-cycle.py` に 3 と 4 を足し、
  1〜4 がすべて OK (終了コード 0)。

## 判断してほしいこと

### Vulkan のデバイスとエンコーダの循環をどう扱いますか

- [ ] RHI オブジェクトの表 (リソース・パイプライン・レイアウト・ディスクリプタ・RT パイプライン・SBT・ディスクリプタプール) を新しいクラス VulkanRhiObjectTables に移し、デバイスとエンコーダの両方がそれを参照する (Vulkan の 10 ファイル前後に及ぶ大きめの移動。挙動は変えない)
- [x] 2 つの呼び出しだけをデバイスの外に出す (RecordTraceRays を関数ポインタを受け取る自由関数に、ディスクリプタプールの確保をエンコーダ作成時に済ませる)。地図の線は消えるが、friend で private を読む結合は残る
- [ ] 見送る。エンコーダはデバイスの実装の一部で、Dx11 / OpenGL と同じ friend の形として受け入れる (地図の ignore_findings は循環の指摘 ID が通し番号で変わるので使えず、指摘は残る)
- [ ] 今は進めない

## 動作確認

1. `python .claude/scenarios/review-map-device-encoder-cycle.py` が終了コード 0 で、1〜4 が OK (Dx12 と Vulkan の循環が地図に出ない)。
2. Debug と Release で PBRApp をビルドして通る (`Source/NativeTools/Compile/Build/build-app.ps1 -App PBRApp -Configuration Debug` と `Release`)。Vulkan 分は `-Configuration Release_Vulkan` も通る。
3. PBRApp を DX12 で起動し、普段どおり描画される (エンコーダ経由のコピー・バリア・描画が変わらない)。Debug ビルドで既知以外の D3D12 デバッグレイヤーの警告が増えていない。
4. PBRApp を Release_Vulkan で起動し (`run-wsl.ps1 -App PBRApp -Configuration Release_Vulkan`、できれば `-VulkanValidation`)、普段どおり描画される。ディスクリプタのバインド (BindDescriptors) と、RT が使える GPU なら環境変数 `SASAMI_VK_RT_SMOKETEST=1` を付けて起動し、Vulkan RT スモークテストが FAIL をログに出さず、検証レイヤーの新しいエラーが出ない。
5. Work Hub のレビュー地図で「構造を読む」をやり直し、Dx12 と Vulkan の両方でデバイスとエンコーダの循環が消えている。

## 回答 (2026-12-04 09:26、Work Hub から)

- Vulkan のデバイスとエンコーダの循環をどう扱いますか: 2 つの呼び出しだけをデバイスの外に出す (RecordTraceRays を関数ポインタを受け取る自由関数に、ディスクリプタプールの確保をエンコーダ作成時に済ませる)。地図の線は消えるが、friend で private を読む結合は残る

## 動作確認の結果 (2026-12-04)

1 本のバックグラウンドで順に流した (出力は `Build/tmp/verify_device_encoder.txt`)。すべて終了コード 0。

| 手順 | コマンド | 結果 |
|------|----------|------|
| 1 | `python .claude/scenarios/review-map-device-encoder-cycle.py` | PASS (1〜4 OK、1 秒) |
| 2 | `build-app.ps1 -App PBRApp -Configuration Debug / Release / Release_Vulkan` | 3 構成とも exit=0 (19 / 37 / 9 秒) |
| 3 | `python .claude/scenarios/20260823-todo196.py` (DX12 Release) | PASS。スクリーンショットにレンガの壁が描かれ、BC アップロード n=385 |
| 3 | `python .claude/scenarios/pso-rhi-ssao.py --config Debug` (DX12 Debug) | PASS。SSAO の on/off・temporal の画像差あり、`D3D12 debug layer enabled.`、既知以外のデバッグレイヤー id なし |
| 4 | `python .claude/scenarios/20260823-todo196.py --config Release_Vulkan` | PASS。テクスチャ付きの壁が描かれる (BindDescriptors が働いている) |
| 4 | `python .claude/scenarios/vulkan-rt-smoke-validation.py` (新規、PBRApp Release_Vulkan + `-VulkanValidation` + SASAMI_VK_RT_SMOKETEST=1) | PASS (25 秒)。exe.log に `Vulkan RT smoke test: PASS (hit=red, miss=blue)`、FAIL なし、検証レイヤー読み込み済み、VUID 0 件 |
| 5 | 手順 1 のシナリオが今のソースから地図をメモリ上で組み直して判定 | Dx12 / Vulkan とも循環なし |

- 検証ログに Warning が 1 件出た: `Undefined-Value-StorageImage-FormatMismatch-ImageView` (RT スモークテストの vkCmdTraceRaysKHR で、シェーダーの出力 Rgba32f と R8G8B8A8_UNORM のイメージビューが合わない)。fd1dd84 の RayTracing.cpp の差分は RecordTraceRays の呼び方だけで、イメージとシェーダーは変わっていないので、この変更で増えたものではない (以前はスモークテストを検証レイヤー付きで流すシナリオが無かった)。
- スクリーンショットの平均輝度は DX12 4.98 / Vulkan 21.14 で、LEARNINGS の 12-01 の値 (19.70 / 50.16) より両方とも暗い。Dx12 の変更は参照の型を IRHIDevice に変えただけで呼ぶ関数は同じ (確認済み) なので、この変更が原因とは考えにくいが、変更前のビルドとは比べていない (未確認)。作業ツリーには別作業の未コミットの Source 変更 (Passes/Fluid ほか) があり、ビルドにはそれも入っている。

### ユーザーに確かめてほしいこと
- Work Hub のレビュー地図で「構造を読む」をやり直し、Dx12 と Vulkan のデバイスとエンコーダの循環の指摘が消えていること。
- PBRApp の画面が 12-01 頃より暗くなっていないか (上の輝度の差。原因は別の変更と見ている)。
