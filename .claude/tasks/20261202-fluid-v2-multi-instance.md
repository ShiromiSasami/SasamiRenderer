---
title: 流体 V2 — 流体シミュレーションの複数インスタンス対応 (煙から、SObject 派生)
status: hold
after: 20261209-merge-renderengine-owners.md
agent: any
model: 
auto: false
priority: 2
created: 2026-12-02
updated: 2026-12-09
source: 20260729-todo204.md (流体 V2 残り) から分割。2026-11-08 の回答で着手すると決まった
---

## 背景
流体のシミュレーションは `RenderEngine` に 1 つずつ値で持っている (`Source/Renderer/Runtime/Renderer.h:1442-1444`)。
- `FluidHeightfieldSim m_fluidSim` (水面)
- `WaterFogSheet m_waterFogSheet` (水面の霧)
- `SmokeVolumeSim m_smokeSim` (煙)

公開関数 (`SetSmoke*`、`SetWaterFogSettings` など) も 1 つを前提にしている。複数にするには、所有をコンテナに移し、
ID かハンドルで指す API と、描画パス (煙の raymarch、VolumetricFog への注入) を数ぶん回す変更が要る。
Renderer.h を触ると約 60 ファイルが再コンパイルになる (AGENTS.md)。
パスの挿入位置: `RendererPassSequence.cpp` の煙 :477 (挿入 :487)、粒子ボリューム :493 (:502)、粒子 :529 (:536)。

同じメンバーは `20261202-renderengine-fluid-system.md` も扱う。このファイルと境界 (所有の移し先とハンドル API をどちらが決めるか) を先に決めてから着手する。

「SObject 対応」は `SObject` (`Source/Application/Object/SObject.h:12`) の派生にすること。StaticModel / PointLight / SpotLight / SkinnedModel / Camera が継承していて、
エディタの配置・選択・Undo もこの型を扱う。流体を派生にすればライトと同じようにエディタから置け、1 オブジェクトが 1 シミュレーションを持つ。

## 回答 (2026-12-02 23:35、Work Hub から)
- どのシミュレーションから複数にしますか: 煙 (SmokeVolumeSim)。焚き火を何か所も置くなど、使い道が分かりやすい
- 置き方: SObject の派生 (例 `SmokeVolume`) にして、エディタやシーンからライトと同じように置く

## 残り
- 所有をコンテナに移す (煙から)、ID / ハンドルで指す API、煙の raymarch と VolumetricFog 注入を数ぶん回す。
- `SmokeVolume` (SObject 派生) を作り、エディタ配置・選択・Undo・シーン保存に対応する。
- 水面 (FluidHeightfieldSim) の複数化は煙の後。

## 完了条件
- 煙を 2 つ以上置いて、それぞれ独立に動き描画される。エディタから追加・削除・移動できる。

## 着手時の調査 (2026-12-07)
背景の「境界を先に決めてから着手する」が未決なので、コードは変えずに止めた。数えた範囲は次のとおり。
- 煙の所有は `Renderer.h:1496` の `SmokeVolumeSim m_smokeSim` 1 つ。`Renderer.h:930-992` に 1 つ前提の `SetSmoke*` / `GetSmoke*` が約 30 本ある。
- 更新は `RendererFrameGraph.cpp:270-300` (風・ボクセル風の受け渡し、Update、等値面メッシュ `m_smokeSurfaceGpu`)、準備は `RendererPassServices.cpp:753`、
  初期化は `RendererInitialization.cpp:726-743`、描画は `SmokeVolumeRenderPass` が `SetSmokeSim(&m_smokeSim)` で 1 つだけ指す。
- `GetSmoke*` / `SetSmoke*` の呼び出しは 20 ファイル・169 か所 (FluidApp.cpp 19、ApplicationFluidControls.cpp 40、DebugRenderCommands.cpp 18、ApplicationCore.h 20 など)。
- VolumetricFog への煙の注入は今のコードに無い (`Source/Renderer` の VolumetricFog* に smoke の参照が 0 件)。背景の「注入を数ぶん回す」は、新しく作る話になる。
- エディタで PointLight を扱う箇所は Application の 21 ファイル・100 か所 (EditorSceneEditor / EditorSceneSnapshot / ObjectInspectorPanel / SceneHierarchyPanel / EditorPicking / EditorGizmo / ApplicationCoreScene など)。SmokeVolume も同じ数の箇所に足すことになる。
- 合わせると 1 回の作業では終わらない量なので、段に分けて進めたい。

## 判断してほしいこと

### 20261202-renderengine-fluid-system (流体・煙・風を所有クラスへ移す) との境界をどうしますか
- [x] 先に renderengine-fluid-system で m_smokeSim などを FluidEffectsSystem に移し、このタスクはその中で煙を複数にする (このタスクは blocked にする)
- [ ] このタスクが先に煙だけを `SmokeVolumeSystem` (煙のコンテナとハンドル API) に移す。renderengine-fluid-system は後でそれを丸ごと FluidEffectsSystem に入れる
- [ ] 今は進めない

### 既存の 1 つ前提の API (SetSmoke* / GetSmoke*、169 か所) はどう扱いますか
- [ ] 残して「既定の煙 (ID 0)」を指すようにし、FluidApp や debug コマンドは今のまま動かす。複数を扱う新 API を別に足す
- [x] すべて ID 付きに書き換える
- [ ] 今は進めない

### 段の分け方をどうしますか
- [x] 段 1: レンダラーで複数の煙を持ち描画する (debug コマンド `smoke.add` などで 2 つ置いて確認)。段 2: SObject 派生の SmokeVolume とエディタ配置・Undo・保存。段ごとに別タスクにする
- [ ] 1 つのタスクのまま、何回かに分けて進める

### VolumetricFog への煙の注入 (今は無い) を範囲に入れますか
- [ ] 入れない。煙の raymarch を数ぶん回すだけにし、注入は別タスクにする
- [x] 入れる

## 回答 (2026-12-07 20:22、Work Hub から)

- 20261202-renderengine-fluid-system (流体・煙・風を所有クラスへ移す) との境界をどうしますか: 先に renderengine-fluid-system で m_smokeSim などを FluidEffectsSystem に移し、このタスクはその中で煙を複数にする (このタスクは blocked にする)
- 既存の 1 つ前提の API (SetSmoke* / GetSmoke*、169 か所) はどう扱いますか: すべて ID 付きに書き換える
- 段の分け方をどうしますか: 段 1: レンダラーで複数の煙を持ち描画する (debug コマンド `smoke.add` などで 2 つ置いて確認)。段 2: SObject 派生の SmokeVolume とエディタ配置・Undo・保存。段ごとに別タスクにする
- VolumetricFog への煙の注入 (今は無い) を範囲に入れますか: 入れる

## 回答を受けた整理 (2026-12-09)
- 前提の `20261202-renderengine-fluid-system.md` は、2026-12-09 に `20261209-merge-renderengine-owners.md` の段 1 へ未着手のまま統合された。
  統合先は status: todo で、`m_smokeSim` は `Source/Renderer/Runtime/Renderer.h:1543` にまだ RenderEngine のメンバーとして残っている。
  回答どおり、このタスクは統合先の完了を待つ hold にした。統合先の段 2 (仮想ジオメトリ) は独立なので、段 1 が済んだ時点で手で todo に戻してもよい。
- 回答の「段ごとに別タスク」に合わせ、このタスクは段 1 だけを扱う。段 2 は `20261209-smoke-volume-sobject.md` (このタスクの完了待ちの hold) に分けた。

## このタスクの範囲 (段 1)
- FluidEffectsSystem (統合先で作る所有クラス) の中で、煙をコンテナに入れて ID で指す。
- 既存の `SetSmoke*` / `GetSmoke*` (着手時に数え直す。2026-12-07 は 20 ファイル・169 か所) をすべて ID 付きに書き換える。
- 煙の raymarch (`SmokeVolumeRenderPass`)、更新 (`RendererFrameGraph.cpp`)、準備 (`RendererPassServices.cpp`) を数ぶん回す。
- VolumetricFog への煙の注入を新しく作り、数ぶん回す。
- debug コマンド `smoke.add` / `smoke.remove` などで 2 つ以上置けるようにする。
- 完了条件: debug コマンドで煙を 2 つ置き、それぞれ独立に動き、raymarch と VolumetricFog の両方に描画される。FluidApp の既存の煙シナリオが通る。
