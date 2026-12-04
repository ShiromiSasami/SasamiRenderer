---
title: "FBX の同期ロードの回避策を外し、Bistro を非同期ロードに戻す"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-04
updated: 2026-12-04
source: "20260823-todo194 の調査結果 (2026-12-04)"
---
## 背景
2026-08 に、FBX をワーカーで読むとプロセスが約 19 秒後に終了する問題が出て、FBX だけ同期ロードにしていた。
20260823-todo194 で原因が分かった。ワーカーや ufbx ではなく、GI の復元でプローブバッファを GPU の使用中に解放していたことが原因で、
今のコードは `IrradianceProbeGrid.cpp:316-320` の `WaitForGPU()` で直っている。回避策は残っていて、ロード中に約 8.5 秒 (Debug) メインスレッドが止まる。

## やること
- 同期ロードにしている 3 か所を非同期 (`LoadModelAsync`) に戻し、コメントを消す。
  - `Sample/PBRApp/RenderingAppScene.cpp:120-124`
  - `Sample/FluidApp/FluidApp.cpp:388`
  - `Source/Application/Editor/EditorModelSpawner.cpp:18` (FBX だけ同期になっているかを先に確かめる)
- FluidApp と EditorModelSpawner は、非同期にしたときに読み終わりを待つ側 (呼び出し元が戻り値やメッシュをすぐ使っていないか) を確かめる。

## 完了条件
- Debug と Release の PBRApp・FluidApp で、Bistro の `.smesh` を消してから起動し、240 s 以上落ちない。`[Exit]` は close-app の WM_CLOSE だけ。
- Debug のログに D3D12 の id=921 (final-release 中の CORRUPTION) が出ない。

## メモ
- Dx12 の `DestroyRhiResource` は即座に解放する (`Dx12GraphicsDeviceResource.cpp:512-537`)。GPU が使っている最中に呼ぶ箇所がほかにもあれば同じ問題になる。洗い出しはこのタスクの範囲外。
