---
title: "Renderer の直下ディレクトリ間の逆向き include を切る (G6 の分割案)"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-06
updated: 2026-12-06
source: "20261017-todo065 の G6 (循環 include の再計測) から切り出した"
---
20261017-todo065 の G6 で再計測した結果から作った案。計測は `python -I .claude/scenarios/renderer-include-cycles.py` で取り直せる。

## 計測 (2026-12-06)
- `Source/Renderer` の .h 371 本のあいだに、ヘッダ同士の循環 (強連結成分) は 0 件。2026-10-17 に挙げた「循環 include」は、ファイル単位では今は無い。
- 直下ディレクトリの単位では、両方向に include がある組が 8 組ある。数字は「片方向の include 数 (うちヘッダからの数)」。

| 組 | 向き A | 向き B | 案 |
|----|--------|--------|----|
| Scene / VirtualGeometry | Scene→VG 3 (h 3) | VG→Scene 10 (h 6) | 案 B |
| Scene / RayTracing | Scene→RT 5 (h 3) | RT→Scene 10 (h 3) | 案 C |
| Config / RayTracing | Config→RT 1 (h 1) | RT→Config 4 (h 4) | 案 A |
| Scene / Resources | Scene→Res 10 (h 5) | Res→Scene 2 (h 0) | 案 D |
| GI / RayTracing | GI→RT 2 (h 2) | RT→GI 1 (h 0) | 案 D |
| GI / Passes | GI→Passes 1 (h 0) | Passes→GI 1 (h 1) | 案 D |
| Passes / RenderGraph | Passes→RG 49 (h 1) | RG→Passes 2 (h 0) | 変えない |
| Backends / RHI | Backends→RHI 12 (h 11) | RHI→Backends 4 (h 0) | 変えない |

## 案
- 案 A: `Config/RenderSettings.h:5` の `#include "Renderer/RayTracing/RayTracingScene.h"` を外す。RenderSettings.h の中に RayTracingScene の名前は出てこない (使っている `RayTracingPerformancePreset` は `Renderer/Graphics/RendererEnums.h:76`)。Config→RT の唯一の線で、RayTracingScene.h 経由で Scene/RenderProxy.h と Mesh.h が設定の利用者全部に入っている。外すと、この経路に頼っている .cpp がコンパイルできなくなる可能性があり、そこに直接の include を足す。20261202-renderer-settings-layer (RenderSettings を設定の枠へ移す) と同じファイルを触るので、順番を合わせる。
- 案 B: `SceneSubmitter::DrawItem` を独立したヘッダ (例 `Scene/SceneDrawItem.h`) に出し、VG の 4 ヘッダ (`ClusterDrawSubmitter.h:7`、`ClusterFrameUpdate.h:4`、`ClusterInstanceBuffer.h:4`、`ClusterMaterialTable.h:3`) はそちらを include する。VG のヘッダが使っているのは `SceneSubmitter::DrawItem` だけ (各ファイルの 33/49/59/66 行付近)。`SceneSubmitter` 側は `using DrawItem = ...;` で名前を残す。SceneSubmitter.h→VG の 3 本 (`SceneSubmitter.h:9-11`) は、SceneSubmitter が DAG ストアを持っているので残る。新しいヘッダも Scene に置くので、計測の「両方向の組」からは Scene/VirtualGeometry は消えない。効くのは、VG のヘッダが SceneSubmitter.h 全体 (VG のストアを含む) を読まなくなる点で、完了条件は「VG の 4 ヘッダが SceneSubmitter.h を include しない」にする。review-map では Scene と VG はどちらも seg.render-core なので、ディレクトリをまたぐこと自体は決まりに反しない。
- 案 C: Scene を RayTracing より下に置き、Scene→RT の線を切る。`Scene/EnvironmentManager.h:3` は `SWRTExecutor&` しか使わないので前方宣言にする。`Scene/SceneSynchronizer.h` は `SWRTExecutor::FrameContext` を返すので前方宣言では済まず、Scene と RT をつなぐ役なので `Runtime/` へ移す。`Scene/SceneSubmitter.cpp` の DxrRayTracer.h / RayTracingScene.h は .cpp だけなので後回しでよい。RT→Scene (RenderProxy、LightSystem) は下向きなので残す。
- 案 D: .cpp だけの逆向き (`Resources/RenderTargetPool.cpp`・`RenderTargetPoolSwrt.cpp`→`Scene/LightSystem.h`、`RayTracing/SWRTExecutor.cpp`→`GI/IrradianceProbeGrid.h`、`GI/ReflectionProbeSystem.cpp`→`Passes/Core/RenderPassSetupContext.h`) は再コンパイル範囲に効かないので、今は触らない。
- 変えない: Passes/Core と RenderGraph は `render-graph-layering.py` で同じセグメント (seg.render-graph) として扱っており、RG→Passes は `RenderGraph.cpp` の 2 本だけ。RHI→Backends は `RHI/GraphicsRuntime.cpp` がバックエンドを作る工場なので、この向きは設計どおり。

## 判断してほしいこと
### どの案を進めますか (複数可)
- [x] 案 A (RenderSettings.h の未使用の RayTracingScene.h include を外す)
- [x] 案 B (SceneSubmitter::DrawItem を独立したヘッダに出す)
- [x] 案 C (EnvironmentManager.h を前方宣言にし、SceneSynchronizer を Runtime/ へ移す)
- [ ] 今は進めない (計測だけ残しておく)

## 回答 (2026-12-06 10:03、Work Hub から)

- どの案を進めますか (複数可): 案 A (RenderSettings.h の未使用の RayTracingScene.h include を外す)、案 B (SceneSubmitter::DrawItem を独立したヘッダに出す)、案 C (EnvironmentManager.h を前方宣言にし、SceneSynchronizer を Runtime/ へ移す)
