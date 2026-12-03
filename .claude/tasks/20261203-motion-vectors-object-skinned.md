---
title: "モーションベクターに動く物体とスキニングの動きを入れる"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-03
updated: 2026-12-03
source: "20260823-todo198 の残り (Docs/Notes/temporal-upscaling-prereqs.md の「制限」)"
---
## やること
- 今の `MotionVectorRenderPass` (`Shaders/Effects/PostProcess/MotionVector_PS.hlsl`) は深度からカメラの動きだけを出す。
  動く物体 (前フレームのワールド行列) とスキニング (前フレームのボーン) の動きを足す。
- 方式の候補: GBuffer に速度 RT を足して各ドローが前フレーム行列で書く (UE の velocity pass と同じ形)、または動く物体だけ別パスで上書き。
- 前フレームのワールド行列とボーン行列をどこに保持するかを先に決める。

## 完了条件
- PBRApp のキツネ (スキニング) の上で、カメラ静止時のモーションベクターが 0 でなくなる。
- 静止した背景は今と同じ値のまま。
- 値を見るデバッグビューか CLI がある。
