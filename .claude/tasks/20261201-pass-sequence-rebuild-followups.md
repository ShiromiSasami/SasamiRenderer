---
title: パスシーケンスを組み直したときの GPU 待ち・海と煙の順序・他バックエンドでの空シーケンスを確かめる
status: done
agent: claude
model: 
auto: false
priority: 3
created: 2026-12-01
updated: 2026-12-02
source: verify-improve-render-pass-list-command の実装レビュー (2026-12-01)
---

## 背景

`render.passes seq remove|add` を足し、`RenderEngine::EnsureTaggedPassesInserted()` で組み直し後の差し直しをまとめたときのレビューで、次の 3 点が未確認のまま残った。どれも今回の変更より前からある経路だが、pipe から繰り返し呼べるようになった。

## やること

- GPU 待ち: `RenderEngine::SetRenderPassSequence` (RendererPassSequence.cpp) は `WaitForGPU` を呼ばずにパスを作り直す (`ClearPasses` だけが待つ)。古いパスの GPU リソースが使用中に解放されないかを、`RenderPassRegistry::ReplaceWithCustomPassSequence` と各パスの解放経路で確かめる。Debug ビルド + D3D12 debug layer で `render.passes seq remove Skybox` / `add Skybox` を続けて流し、エラーが出ないかも見る。
- 海と煙の順序: `EnsureTaggedPassesInserted` では `EnsureFluidSurfacePassInserted` が OceanSurface / FoamSprites / Underwater を先に FluidSurface の直後へ入れ、その後で SmokeVolume が FluidSurface の直後に入るので、海があるシーンでは煙が海より前に来る可能性がある。海のあるシーン (WaveApp か FluidApp) で、起動直後と `render.passes seq add Skybox` 後の `render.passes list` を比べる。
- 他バックエンド: シーケンスにそのバックエンドで作れないパスがあると `GetRenderPassSequence()` は空を返す (RenderPassRegistry.cpp `SetRenderPassSequence`)。DX11 / Vulkan / OpenGL で `render.passes seq` が空になるかを見る。空なら PBRApp のパスビルダーのチェックボックスも OpaqueGBuffer だけのシーケンスを作ってしまう (コマンド側は ERR を返すようにした)。

## 完了条件

- 3 点それぞれについて、問題があるかどうかを根拠 (ファイルと行、実行したコマンドと結果) 付きで本文に書き、問題があれば直すか別タスクにする。

## 結果 (2026-12-02)

3 点とも、組み直しが新しく起こす問題は見つからなかった。コードは変えていない。確かめ方はシナリオ `.claude/scenarios/render-pass-rebuild-order-backends.py` にした (ビルド無しで約 1 分、PASS)。

### GPU 待ち
問題なし。組み直しで解放されるパスは無い。
- `RenderPassRegistry::BuildPassesFromSequence` は `m_builtinPasses` の shared_ptr をコピーするだけ (`Source/Renderer/Passes/Core/RenderPassRegistry.cpp:24-34`)。`ReplaceWithCustomPassSequence` はノードを作り直すが、パスの持ち主は `m_builtinPasses` のまま (同 48-55)。
- 差し直すパスはすべて RenderEngine のメンバーが持っている (`m_fluidSurfaceRenderPass`、`m_smokeVolumeRenderPass`、`m_oceanSurfaceRenderPass` など。`Source/Renderer/Runtime/RendererPassSequence.cpp:109-332, 384-510`)。`FluidBackdropCopy` だけはその場で作るが、メンバーに入れて使い回す (同 483-485)。
- 実行: PBRApp Debug (exe.log に `D3D12 debug layer enabled.`) で `render.passes seq remove Skybox` / `add Skybox` を 5 回続けて送った。アプリは応答し続け、[D3D12] の行は 26 行で id は 1328/745/820/821 (既知の無害なものだけ)。

### 海と煙の順序
組み直しで順序は変わらない。ただし起動時から、煙は海より前にある。
- CinemaApp (海を描く唯一のアプリ) の起動直後と、`seq remove Skybox` / `add Skybox` 後の `render.passes list` は同じだった: `...,Skybox,FluidBackdropCopy,FluidSurface,Particles,SmokeVolume,ParticleVolume,OceanSurface,FoamThickness,FoamSprites,UnderwaterBackdropCopy,Underwater,AerialPerspective,VolumetricFog,...`。
- WaveApp / FluidApp は起動時に海のパスが無く (OceanSurface を入れるのは `SetOceanSurfaceMesh`、呼ぶのは `Sample/CinemaApp/CinemaApp.cpp:686` だけ)、組み直し前後の一覧は同じだった。
- `EnsureSmokeVolumePassInserted` のコメントは「水の後に置いて、水の上の煙を重ねる」(`RendererPassSequence.cpp:454-457`) だが、海の系統 (OceanSurface 以降) に対しては前に来る。今は海と煙を両方出すアプリが無いので見た目には出ない。別タスク `20261202-smoke-before-ocean-order.md` に記録した。

### 他バックエンド
空にならない。
- PBRApp の Release_DX11 / Release_Vulkan / Release_OpenGL で `render.passes seq` はどれも DX12 と同じ 15 項目 (`Shadow,OpaqueGBuffer,...,PostProcess`) を返し、`seq remove Shadow` / `add Shadow` で元に戻った。DX11 と OpenGL は今回 build-app.ps1 でビルドし直した (exit 0、ログに error なし)。
- 他のアプリ (ToonApp の ToonOutline など) を他バックエンドで見てはいない。

## 動作確認

- `python -I .claude/scenarios/render-pass-rebuild-order-backends.py` が終了コード 0 で終わり、最後に `PASS` が出る (約 75 秒。古い exe なら `--build` を付ける)。
  - 手順 1: WaveApp / FluidApp / CinemaApp の Release で、起動時に期待するパス (CinemaApp は OceanSurface / FoamSprites / Underwater / SmokeVolume) があり、`seq remove Skybox` / `add Skybox` の前後で `render.passes list` が同じ。
  - 手順 2: PBRApp の DX11 / Vulkan / OpenGL で `render.passes seq` が空でなく、Skybox の remove / add で元に戻る。
  - 手順 3: PBRApp Debug で Skybox の remove / add を 5 回続けても応答してシーケンスが元に戻り、exe.log に `D3D12 debug layer enabled.` と `[Exit]` があり、既知 id の sev=2 以外の [D3D12] 行が無い。
  - どのアプリも close-app.ps1 の WM_CLOSE で閉じる (`closed through WM_CLOSE` が OK)。
- 共通部品 `sasami_lib.py` に `settled_reply` (一覧が変わらなくなるまで待つ) と `d3d12_lines` / `KNOWN_D3D12_IDS` を足し、`20260826-todo184.py`・`verify-improve-render-pass-list-command.py`・`20261201-vg-nonmesh-raster.py` もそれを使うようにした。3 本とも流して PASS (todo184 は 1 回目に画像比較が NG で、続けた 2 回は PASS。一覧の待ちとは別の箇所)。

## 動作確認の結果 (2026-12-02)

- `python -I .claude/scenarios/render-pass-rebuild-order-backends.py` を流した。終了コード 0、NG 0 件、最後に `PASS` (約 74 秒、ビルド無し)。exe (Release 01:04 / Debug 01:05) より後のコミットは `.claude/` だけで、Source / Shaders / Sample の変更は無いので古い exe ではない。
  - 手順 1: WaveApp / FluidApp / CinemaApp で期待するパスがあり (CinemaApp は OceanSurface / FoamSprites / Underwater / SmokeVolume)、Skybox の remove / add 前後で一覧と水・煙の関係が同じ。
  - 手順 2: PBRApp の Release_DX11 / Release_Vulkan / Release_OpenGL で seq は 15 項目で空でなく、remove / add で元に戻った。
  - 手順 3: PBRApp Debug で 5 回の remove / add 後も応答し seq が元に戻った。exe.log に `D3D12 debug layer enabled.` と `[Exit]` があり、[D3D12] 26 行の id は 1328/745/820/821 だけ。
  - どのアプリも `method=wm_close` で閉じ、プロセスは残らなかった。
- 本文で根拠にした行 (`RenderPassRegistry.cpp:24-34, 48-55`、`RendererPassSequence.cpp:454-457, 483-485`、`CinemaApp.cpp:686` が SetOceanSurfaceMesh の唯一の呼び出し) を今のコードで開いて一致を確かめた。別タスク `20261202-smoke-before-ocean-order.md` があることも確かめた。
- 出力: `Build/tmp/verify_passrebuild.txt`。
