---
title: 流体 V2 — 流体シミュレーションの複数インスタンス対応 (対象の確認待ち)
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-02
updated: 2026-12-02
source: 20260729-todo204.md (流体 V2 残り) から分割。2026-11-08 の回答で着手すると決まった
---

## 背景
流体のシミュレーションは Renderer に 1 つずつ値で持っている (`Source/Renderer/Runtime/Renderer.h:1342-1344`)。
- `FluidHeightfieldSim m_fluidSim` (水面)
- `WaterFogSheet m_waterFogSheet` (水面の霧)
- `SmokeVolumeSim m_smokeSim` (煙)

Renderer の公開関数 (`SetSmoke*`、`SetWaterFogSettings` など) も 1 つを前提にしている。
複数にするには、所有をコンテナに移し、ID かハンドルで指す API と、描画パス (煙の raymarch、VolumetricFog への注入) を数ぶん回す変更が要る。
Renderer.h を触ると約 60 ファイルが再コンパイルになる (AGENTS.md)。
親タスクの原文にある「SObject 対応」は、シーンのオブジェクトの基底 `SObject` (`Source/Application/Object/SObject.h:12`) を指す。
StaticModel / PointLight / SpotLight / SkinnedModel / Camera がこれを継承していて、エディタの配置・選択・Undo もこの型を扱う。
流体を SObject の派生にすれば、ライトと同じようにエディタから置けて、1 つのオブジェクトが 1 つのシミュレーションを持つ形になる。

## 判断してほしいこと

### どのシミュレーションから複数にしますか
- [x] 煙 (SmokeVolumeSim)。焚き火を何か所も置くなど、使い道が分かりやすい
- [ ] 水面 (FluidHeightfieldSim)。池を複数置く
- [ ] 煙と水面の両方を同じ仕組みで
- [ ] 今は進めない

### 置き方はどうしますか
- [x] SObject の派生 (例 `SmokeVolume`) にして、エディタやシーンからライトと同じように置く
- [ ] まずはデバッグコマンドで追加・削除できればよい

## 回答 (2026-12-02 23:35、Work Hub から)

- どのシミュレーションから複数にしますか: 煙 (SmokeVolumeSim)。焚き火を何か所も置くなど、使い道が分かりやすい
- 置き方はどうしますか: SObject の派生 (例 `SmokeVolume`) にして、エディタやシーンからライトと同じように置く
