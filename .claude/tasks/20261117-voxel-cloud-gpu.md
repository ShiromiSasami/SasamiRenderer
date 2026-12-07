---
title: "ボクセル雲 (Nubis³ 方式) を GPU パスにしてフレームに描く"
status: verify
agent: any
model: 
auto: false
priority: 2
created: 2026-11-17
updated: 2026-12-07
source: "20261023-todo008 の続き (CPU 参照は 2026-11-17 に完了)"
---

20261023-todo008 で CPU 参照 (`Source/Renderer/Clouds/VoxelCloudField` / `VoxelCloudMarcher`、FluidApp `cloud.voxel`) を作った。
これを GPU に移し、FluidApp のフレームに雲として描く。

## やること

- density / type / SDF を 3D テクスチャ (R16F か R32F、`CreateRhiTexture3DFromData`) にし、ノイズ 64^3 RGBA を上げる。
  ノイズは 4 チャンネルなので、今の単一チャンネル制限をどう越えるか (4 枚に分けるか RGBA 形式を足すか) を決める。
- CPU の `MarchRay` と同じ手順の PS か CS を書き、深度テスト付きで SceneColor に合成する (`ParticleVolumeRenderPass` が近い前例)。
- CPU 参照と GPU の画像を同じカメラで比べる (完全一致は求めない、差の統計を出す)。

## 完了条件

- FluidApp Release で GPU の雲が描ける。CPU 参照 PNG との差を数値で示す。
- Debug のデバッグレイヤーで新しいエラーが出ない。

## メモ

- voxel.scene の占有は表面の殻なので、Bistro から作ると中空の薄い雲になる。中を埋める処理 (閉じた領域の塗りつぶし) は未着手で、要るかどうかはユーザー判断。

## 20261103-todo235 から統合 (2026-12-05)
CL-3: Nubis³ NVDF 方式の雲 (近距離の飛行視点)。上記の GPU パス化がこの項目の実体で、別に作るものは無い。
- 参考 (要約のみ、原典は未読): Schneider 2023 Nubis³、Schneider 2015/2017 Nubis。
- ノイズテクスチャ雲の残件は `20261205-cloud-sky-integration.md`。

## 実装 (2026-12-07)

- `VoxelCloud_March.hlsli` が CPU の MarchRay の GPU 版。`VoxelCloudRenderPass` (DX12 のみ、タグ VoxelCloud) が全画面 PS で
  シーン深度まで進めて SceneColor に premultiplied で重ねる。深度は固定機能の深度テストではなく、PS で光線の終点を
  シーン深度に切る方式。`GpuVoxelCloudMarcher` (CS + 読み戻し) が `cloud.voxel compare` の GPU 側。
- テクスチャ: SDF R32F、density / type R16F、ノイズは R16F の 3D テクスチャ 4 枚に分けた (RHI を触らずに済むため)。
- コマンド: `cloud.voxel gpu on|off`、`cloud.voxel compare <prefix> [w h] [view=frame|camera] [k=v]`。
- 実測 (Release、synth res=96 voxel=0.5 at=0,20,0、カメラ 0 22 -70 / pitch -0.2、320x180):
  frame meanAbs=0.0012 maxAbs=1 pixelsOver8=0 tMeanDiff=0.00001 tMaxDiff=0.0014 cpuCovered=gpuCovered=12816、
  cpuMs≈30 gpuMs≈3。view=camera meanAbs=0.0004 cpuCovered=2947 gpuCovered=2948。gpu on/off のフレーム差 changedPx=20465。
  Debug でも同じ統計で、[D3D12] 行は既知の id (1328/745/820/821) だけ。
- レビューで CPU の extinction=0 での 0/0 (NaN) を見つけ、GPU と同じく `max(sigmaT, 1e-12)` で割るようにした。
- 未確認: 雲の手前に物体があるときの深度での遮蔽 (確認した視点に物体が無い)、DX11 / Vulkan / OpenGL (パスが DX12 のみ)。
- 制限: レンダープリセットの組み直し (ClearPasses) でパスがグラフから外れ、`cloud.voxel gpu on` を打ち直すまで描かれない
  (`20261207-voxel-cloud-pass-reinsert.md`)。シーン深度の手前の最後のサンプルは 1 ステップ分を丸ごと積分する。

## 動作確認

今は別作業 (スプラット) の `DebugSplatCommands.cpp` が AppFramework.vcxproj に無く、build-app.ps1 では FluidApp が
LNK2001 (RegisterSplatCommands) で止まる。その作業が登録を済ませていれば普通にビルドできる。済んでいなければ、
`Build/tmp/voxelcloud-build/add-splat.props` を PowerShell の MSBuild に `/p:ForceImportAfterCppTargets=<props の絶対パス>` で渡す。

1. `python -I .claude/scenarios/20261117-voxel-cloud-gpu.py --build --launch` → 終了コード 0、最後に PASS。
   compare の `--` 行に meanAbs と tMeanDiff が出る (上の実測とほぼ同じ値になる)。
2. `python -I .claude/scenarios/20261117-voxel-cloud-gpu.py --build --launch --config Debug` → 終了コード 0
   (デバッグレイヤーの行が既知の id だけ)。
3. 目視: `--keep Build/tmp/voxel-cloud-keep` を付けて流し、`frame_gpu_on.png` に白い雲が空の上に出ていること、
   `frame_cpu.png` と `frame_gpu.png` が同じに見えることを見る。
