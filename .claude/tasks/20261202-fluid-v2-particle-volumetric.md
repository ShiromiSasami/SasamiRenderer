---
title: 流体 V2 — volumetric / particle ベースの流体力学 (GPU FLIP + 高さ場の併用)
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-12-02
updated: 2026-12-09
source: 20260729-todo204.md (流体 V2 残り) から分割。2026-11-08 の回答で着手すると決まった
---

## 背景
FluidApp の水は高さ場 (`FluidHeightfieldSim`) で、砕ける波や飛び散る水は表せない。粒子・体積ベースの流体力学へ進める。
方針 (2026-12-02 23:36 回答): FLIP を GPU compute で作り直す (最も重い)。広い水面は高さ場、砕ける所だけ粒子の併用。

## 現状 (2026-12-05 時点)
- GPU 版の FLIP / PBF は未実装。SSFR (Screen Space Fluid Rendering) も未実装。
- CPU FLIP: `Sample/WaveApp/FlipWaterSolver` (`Docs/Notes/waveapp.md`)。CPU のみ、64x16x24 で約 8 万粒子、tall cell / quadtree 付き。
- CPU PBF: `Source/Renderer/Fluid/PbfSolver` と `PbfIsoSurface` (`Docs/Notes/cpu-references.md`)。`fluid.pbf selftest | run`。GPU 版の前に作った CPU 参照。
- 粒子からの表面と体積描画: `GpuIsoSurfaceExtractor` (GPU marching tetrahedra)、`ParticleVolumeRenderPass`。
- 飛沫粒子: `20260913-todo091.md` の A5 (Akinci 忠実版)。

## やること
- GPU FLIP (P2G / 圧力解 / G2P、近傍は格子) を RHI 経由で作る。DX12 専用にしない。WaveApp の CPU FLIP を参照実装にして許容誤差で照合する。
- 高さ場との結合 (広い水面は高さ場、砕ける所だけ粒子) の境界の置き方を設計する。
- 粒子の描画方式を決める。候補は SSFR (todo057 の元の案、下記) と既存の `GpuIsoSurfaceExtractor`。SSFR は候補として残す。
- 作る前に WaveApp FLIP / PbfSolver / A5 のどれを土台に流用できるか確かめる。

## 完了条件
2026-12-07 の回答で、このタスクは (a) GPU FLIP 本体と CPU 照合だけにした。描画と on/off は `20261209-fluid-flip-draw-onoff.md`、
高さ場との併用は `20261209-fluid-flip-heightfield-coupling.md`、飛沫と霧は `20261209-fluid-flip-spray-mist.md` (どれも hold) に分けた。
- GPU FLIP (P2G / 圧力解 / G2P) が RHI 経由で DX12 / DX11 / Vulkan / OpenGL の 4 つで動く。
- `fluid.flip selftest` が同じ初期粒子で CPU 参照と GPU を数ステップ進め、許容誤差で一致を返す (4 バックエンドとも)。
- Debug のデバッグレイヤで 0 エラー。
- (元の完了条件のうち「FluidApp で粒子が動いて見える」「高さ場との併用」「on/off の A/B と画像差分」は上の 3 タスクへ移した)

## 20261001-todo090 から統合 (2026-12-05)
2026-10-01 ユーザー依頼「世の中には大量に GitHub に流体の素晴らしいサンプルがあり直近様々な環境でニュースとして取り上げられている、それらを参考に流体機能を追加して」。
- 既存: 流体は未実装ではない。`FluidHeightfieldSim` (2D 高さ場)、`FluidHeightfield_CS.hlsl` / `SmokeVolume_CS.hlsl`、`Source/Renderer/Passes/Fluid/` (FluidSurface / FluidBackdropCopy / SmokeVolume)。
- 論点: 検索で挙がった matsuoka-601/WebGPU-Ocean、pablode/flut などは SPH / PIC-FLIP の粒子法で、高さ場とは別系統。
  高さ場は軽いが飛沫・分裂・3 次元の流れを原理的に表せない。粒子法に寄せるなら Screen Space Fluid Rendering (Green 2010) が別途要る。
- 注意: 上記サンプル名は検索結果からの二次情報。採用前にリポジトリ本体を読んで裏を取る。
- 着手順 (煙から) は 2026-09-26 に回答済み。粒子化の方針は今回の回答 (GPU FLIP) で決まった。

## 20261020-todo057 から統合 (2026-12-05)
PBF 流体 段 2 (2026-10-20 登録。段 1 = CPU 参照 `PbfSolver` / `fluid.pbf selftest` は完了)。
- GPU PBF: CS で近傍グリッド (counting sort)、λ、Δp、速度、XSPH。CPU 参照と許容誤差で一致を確認する。
- 描画は SSFR (van der Laan 2009 の深度 + 曲率フロー or 両側フィルタ、厚み → 屈折/吸収)。
- RHI 経由で実装し、DX12 専用にしない。
- 今回の回答は FLIP 優先なので、PBF の GPU 化は FLIP の後か、近傍グリッドと SSFR の部品共有で進める。

## 20261117-ocean-spray-mist から統合 (2026-12-05)
海の波しぶきを霧 (mist) に変わる表現にする (滝のしぶき表現を参考に)。Work Hub 2026-11-17「海の波表現はもっと、霧になる感じで滝の表現とかで。GitHub とかに実装例があるはずだから確認して」。
- 背景: CinemaApp の波しぶきは `SurfFoamParticles` (Ihmsen 2012) の spray / foam / bubble 粒で、spray は FoamSprite_PS の透明な水球 + モーションブラーのカプセル。
  細かい霧に変わる段階が無く、しぶきが粒のまま消える。
- 調査結果 (2026-11-17): リアルタイムで「しぶきが霧になる」ところまで作り込んだオープンソース実装は見つからなかった。参考 (検索要約のみ、原典は未読):
  - DreamWorks "Dragon 3 InstaFalls" (オフライン): 消える spray 粒を別の mist シミュレーションのエミッタにする
  - Wētā FX Loki (Avatar 2、オフライン): bulk / spray / mist / bubble を別ソルバーで持つ
  - Nielsen & Østerby 2013 "A two-continua approach to Eulerian simulation of water spray"
  - Chentanez & Müller 2010 (SCA): リアルタイム、滝の粒と spray を引き伸ばした楕円で描く
  - sebbasim/GodotOceanWaves: 泡量 (ヤコビアン) で spray を選び、ビルボードを dissolve させて霧化を表す
  - RealTimeVFX "Season" の滝: マスク付き粒の重ね描き (様式化寄り)
  - Storm Breakers (Unity URP): ライセンス未確認
- 実装案 (未着手):
  1. spray 粒が寿命・減速・岩衝突で消えるときに mist 粒を数個出す (InstaFalls 方式)。mist は風で流れ、膨らみ、薄くなる。
  2. mist 粒を 3D グリッドへスプラットし、`ParticleVolumeRenderPass` (Frostbite 積分 + 自己影 + 多重散乱近似) か、WaterFogSheet と同じ froxel fog への注入で描く。
  3. 砕波の波頭 (ヤコビアン小) から風下へ流れる spindrift も同じ mist に入れる。
- 回答 (2026-11-17 21:44): 滝表現で横断的に。描画は (a) 体積 (ParticleVolume 流用) と (b) froxel fog 注入の両方を作り、切り替えられるようにする。
  (CinemaApp の海だけか、滝そのものの新規表現も作るか、の問いへの回答は「滝表現で横断的に」)。

## 着手前の調査と設計 (2026-12-07)
コードはまだ変えていない。調べた事実 (どれも今のコードで確認済み) と、それに基づく設計案を残す。

### 流用できるもの
- CPU 参照: `Sample/WaveApp/FlipWaterSolver` の一様格子の経路 (tall cell と quadtree を切った状態) を GPU 版の照合相手にする。
  ただし WaveApp のサンプル内にあり、FluidApp からはリンクできない。照合には、一様格子の FLIP 本体 (P2G / 分類 / 投影 / 外挿 / G2P / 移流)
  を `Source/Renderer/Fluid/` か `Source/Application/` に移す必要がある。tall cell / quadtree / 光学層は WaveApp 側に残す想定。
  圧力解は CPU が MIC(0)-PCG なので、GPU 側を Jacobi や red-black GS にするとビット一致はしない。照合は粒子位置・速度・最大発散の許容誤差で行う。
- P2G: `GpuParticleVolumeSplatter` の固定小数点 InterlockedAdd (順序に依らず決定的) をそのまま P2G の重み付き加算に使える。
- 近傍格子: `PbfSolver` の格子ハッシュは CPU。GPU の counting sort は未実装なので新規。
- 描画: 最初は既存の `GpuIsoSurfaceExtractor` (GPU marching tetrahedra) と `FluidDebugParticlesRenderPass` で出す。SSFR は後段の候補として残す。
- A5 (Akinci 飛沫) は `Sample/CinemaApp/SurfFoam*` にしかなく CinemaApp 専用。FLIP の後段で、FLIP 粒子から飛沫を出す形にする。

### バックエンドの現状 (判断が要る点)
- RHI の compute でバッファ UAV を束ねる `SetComputeUnorderedAccessView` は DX12 バックエンド (`Source/Renderer/Backends/DirectX12/Dx12GraphicsDevice.cpp`) にしか実装がない。
  `inlineRootDescriptor` を解釈するのも `Dx12GraphicsDeviceResource.cpp:576` だけ。
- そのため既存の GPU compute (`GpuParticleVolumeSplatter.cpp:74`、`GpuWindParticleStepper.cpp:44`、`GpuCrowdUpdater.cpp:82`、`GpuHzbBuilder.cpp:115` など) はすべて DX12 以外で初期化を断っている。
- FluidApp の水 `FluidHeightfieldSim` も `ID3D12RootSignature` を直接持つ DX12 専用 (`FluidHeightfieldSim.h:272`)。
- 「DX12 専用にしない」を今回守るには、Vulkan / DX11 / OpenGL の RHI に compute のバッファ束縛を足す基盤の作業が先に要る。

### GPU FLIP の段 (案)
1. 粒子 → 格子: clear → P2G (u / v / w の面ごとに重みと運動量を固定小数点で加算) → 正規化とセル分類 (fluid / air / solid)。
2. 速度の保存 → 重力と壁の境界速度 → 発散 → 圧力 (Jacobi か red-black GS を N 回) → 投影 → 速度の外挿。
3. 格子 → 粒子: G2P (FLIP / PIC 混合、flipRatio 0.95) → 移流 (RK2) と壁への押し戻し (`ConfineToDomain` と同じ規則)。
4. 自己テスト `fluid.flip selftest`: 同じ初期粒子で CPU と GPU を数ステップ進め、位置・速度・最大発散を許容誤差で比べる。

### 高さ場との境界 (案)
- 参考: Thürey et al. 2007 "Real-time Breaking Waves for Shallow Water Simulations"、Chentanez, Müller & Kim 2014 "Coupling 3D Eulerian, Heightfield and Particle Methods for Interactive Simulation of Large Scale Liquid Phenomena" (どちらも検索要約のみで原典は未読)。
- 高さ場の一部に FLIP の箱を置く。最初は一方向: 箱の側壁の境界速度と、側壁近くの粒子の補充を高さ場の高さと速度から決める。
- 次に双方向: 箱の内側にある高さ場のセルを FLIP の列の高さ (`ColumnHeights` 相当) で上書きし、境界の数セルで両者を混ぜる。

### 段の分け方 (案)
このタスクは 1 回では終わらない。次の順でタスクを分ける予定。
(a) GPU FLIP 本体と CPU 照合、(b) FluidApp で描画と on/off、(c) 高さ場との結合、(d) 飛沫と霧 (ocean-spray-mist の統合分)。

## 判断してほしいこと

### GPU FLIP を DX12 以外のバックエンドでも動かすのはいつにしますか
- [ ] まず DX12 で作り、DX12 専用であることを負債としてノートに書く。他のバックエンドは compute 基盤を整える別タスクで後から対応する
- [x] 先に Vulkan / DX11 / OpenGL の RHI に compute のバッファ束縛を足し、GPU FLIP は最初から全バックエンドで動かす
- [ ] まず DX12 と Vulkan の 2 つで作る (DX11 / OpenGL は後回し)
- [ ] 今は進めない

### 上の「段の分け方 (案)」で (a)〜(d) の別タスクに分けてよいですか
- [x] 分ける。このタスクは (a) GPU FLIP 本体と CPU 照合だけにする
- [ ] 分けずに、このタスクで全部進める

## 回答 (2026-12-07 20:20、Work Hub から)

- GPU FLIP を DX12 以外のバックエンドでも動かすのはいつにしますか: 先に Vulkan / DX11 / OpenGL の RHI に compute のバッファ束縛を足し、GPU FLIP は最初から全バックエンドで動かす
- 上の「段の分け方 (案)」で (a)〜(d) の別タスクに分けてよいですか: 分ける。このタスクは (a) GPU FLIP 本体と CPU 照合だけにする

## 進捗

### 段 1 済み (2026-12-09): RHI の compute バッファ束縛を 4 バックエンドで動かす
- 2026-12-07 の調査の訂正: DX12 専用なのは inline root descriptor (`SetComputeUnorderedAccessView` など) だけだった。
  descriptor table (`SetComputeDescriptorTable`) は 4 バックエンドとも実装がある。足りなかったのは次の 3 つ。
  - シェーダーの形式がバックエンドごとに違う。`Source/Renderer/RHI/RhiComputeShaderSource.h/.cpp` の `LoadRhiComputeShader` を足した。
    DX12 は DXC cs_6_0、Vulkan は DXC → SPIR-V、DX11 は FXC cs_5_0、OpenGL は事前生成した GLSL (`Shaders/Compute/Generated/`) を返す。
  - DX11 と OpenGL は table の slot 番号をそのままレジスタ番号に使っていた。layout の `baseRegister` (OpenGL のバッファ UAV は +16) を引くように直した。
  - OpenGL は compute の書き込みとコピーの間にバリアが無かった。UnorderedAccess から出る遷移で `glMemoryBarrier(GL_ALL_BARRIER_BITS)` を出す。
- GLSL は `Source/NativeTools/Compile/ShaderGen/compute_glsl_gen.py` で HLSL から生成する (`Shaders/Compute/GlslKernels.txt` に並べる、`--check` で古さを判定)。
- 確認用に `rhi.compute selftest` (`Shaders/Compute/RhiComputeSelfTest_CS.hlsl`、t0/t1/u0/u1、1000 要素と InterlockedAdd の合計を CPU と比べる) を足した。
- 決まりと既知の制限は `Docs/Notes/build-and-debug-tools.md` の「RHI compute on every backend」。
- 確認 (FluidApp): Release / Release_DX11 / Release_Vulkan / Release_OpenGL / Debug で `.claude/scenarios/rhi-compute-backends.py` が PASS。
  Debug のデバッグレイヤーは既知の sev=2 (1328/745/820/821) だけ。
- コミットはしていない。作業ツリーが HEAD・main と約 1,400 ファイル食い違っていて (以前からの未コミットの変更)、
  `SasamiRenderer.vcxproj` にも無関係な差分が多く、この段の分だけを切り出せないため。

### 残り
- 段 2: `Sample/WaveApp/FlipWaterSolver` の一様格子の経路 (P2G / 分類 / 投影 / 外挿 / G2P / 移流、MIC(0)-PCG) を
  `Source/Renderer/Fluid/` へ移す。tall cell / quadtree / 光学層は WaveApp に残す。WaveApp の FLIP selftest (`FlipWaterSelfTest.cpp`) が変わらず通ることを確かめる。
  FlipWaterSolver.cpp は 881 行で tall cell の分岐が混ざっているので、移す前に分け方を読んで決める。
- 段 3: GPU FLIP のカーネル (上の「GPU FLIP の段 (案)」1〜3) を `LoadRhiComputeShader` の決まりで書き、`fluid.flip selftest` で CPU と許容誤差で照合する (4 バックエンド)。
  GL は SSBO binding が 8 個しか保証されず、今の規則では u0 が binding 16 になる (この PC のドライバでは動く)。
  カーネルのバッファ数が増えるので、着手時に `GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS` を確かめ、足りなければ binding をレイアウト内で連番に振る案 (2026-12-09 レビューの別案) に切り替える。

## 動作確認

### 段 1: RHI compute の 4 バックエンド
FluidApp を Release / Release_DX11 / Release_Vulkan / Release_OpenGL / Debug でビルドし、それぞれを起動して `rhi.compute selftest` を 2 回流す。
期待する結果は、どれも `OK backend=<dx12|dx11|vulkan|opengl>` で、引数なしは `ERR usage`、`[Exit]` 行があること。
Debug では D3D12 の sev=0/1 が 0 件。生成 GLSL が HLSL と食い違っていないことも `--check` で見る。
ビルド込みで約 8 分 (差分なしなら約 1 分)。

```verify
python -u -I .claude/scenarios/rhi-compute-backends.py --build
```
目視: なし

## 自動実行メモ (2026-12-09 16:41)

## 動作確認の結果

Work Hub が `## 動作確認` のコマンドを流し、すべて終了コード 0 でした (目視の確認なし。AI のセッションは使っていません)。

- `python -u -I .claude/scenarios/rhi-compute-backends.py --build` → 終了コード 0 (90.2 秒)

```
OK FluidApp: no process left
OK FluidApp exe.log of this run has an [Exit] line
OK Release_Vulkan: known configuration
OK build FluidApp Release_Vulkan
OK FluidApp Release_Vulkan exe is newer than sources
OK FluidApp Release_Vulkan not already running
OK FluidApp pipe ready (render.get -> OK)
OK rhi.compute selftest -> Release_Vulkan: OK backend=vulkan
OK rhi.compute selftest -> Release_Vulkan: second run also OK (cached pipeline)
OK rhi.compute -> Release_Vulkan: usage error without selftest
-- FluidApp close pid=55868 method=wm_close windows=1 ms=147
OK FluidApp: closed through WM_CLOSE (not forced)
OK FluidApp: no process left
OK FluidApp exe.log of this run has an [Exit] line
OK Release_OpenGL: known configuration
OK build FluidApp Release_OpenGL
OK FluidApp Release_OpenGL exe is newer than sources
OK FluidApp Release_OpenGL not already running
OK FluidApp pipe ready (render.get -> OK)
OK rhi.compute selftest -> Release_OpenGL: OK backend=opengl
OK rhi.compute selftest -> Release_OpenGL: second run also OK (cached pipeline)
OK rhi.compute -> Release_OpenGL: usage error without selftest
-- FluidApp close pid=5492 method=wm_close windows=1 ms=89
OK FluidApp: closed through WM_CLOSE (not forced)
OK FluidApp: no process left
OK FluidApp exe.log of this run has an [Exit] line
OK Debug: known configuration
OK build FluidApp Debug
OK FluidApp Debug exe is newer than sources
OK FluidApp Debug not already running
OK FluidApp pipe ready (render.get -> OK)
OK rhi.compute selftest -> Debug: OK backend=dx12
OK rhi.compute selftest -> Debug: second run also OK (cached pipeline)
OK rhi.compute -> Debug: usage error without selftest
-- FluidApp close pid=56468 method=wm_close windows=1 ms=629
OK FluidApp: closed through WM_CLOSE (not forced)
OK FluidApp: no process left
OK FluidApp exe.log of this run has an [Exit] line
OK Debug: no D3D12 debug-layer message of severity 0/1
PASS
```
