---
title: マルチスキャッタのエネルギー補正を IBL の有無から切り離す
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-06
updated: 2026-12-06
source: "20261017-todo064 の M8 (height-correlated Smith / multiscatter) の洗い出しで見つけた"
---
## 背景
直接光とスペキュラ IBL のマルチスキャッタ補正 (Turquin 2019、`1 + F0 (1/E - 1)`) は `SpecularEnergyCompensation`
(`Shaders/Raster/Lighting/PBR/PBR_SpecularIbl.hlsli:13-18`) にある。この関数は `u_iblParams.x <= 0.5` のとき 1 を返す。
LUT が IBL のリソースと一緒にしか読み込まれないためで、`u_iblParams.x` は `LightSystemShadow.cpp:640` で iblEnabled から入る。
プロジェクトの方針では IBL を使わない (`render.ibl` は 0) ので、実際の描画では補正が掛かっていない (2026-12-06 にコードで確認、画像では未確認)。

DXR の `EvaluateBrdf` (`Shaders/RayTracing/DXR/RayTracing_Shading.hlsli:71`)、ネイティブ 3 バックエンドの `EvaluatePbr`
(`Shaders/Native/NativePbr.hlsli:44`)、SWRT のヒット点シェーディングにも補正が無い。

## やること (着手前にプランを書いて承認を取る)
- BRDF LUT (`RendererMathUtility::GenerateBrdfLut`、64x64) を IBL と別に常に作って束ねるか、LUT を使わない解析近似
  (例: Karis 2014 の EnvBRDFApprox) で E を出すかを決める。後者は LUT と値がずれるので誤差を測る。
- ラスタ (Deferred / Forward)、DXR、SWRT、ネイティブで同じ E を使う。
- 粗い金属が明るくなるので、PBRApp で on/off の切り替えと imgdiff を用意する。

## 完了条件
- `render.ibl 0` でも粗い金属の直接光に補正が掛かり、切り替えで画像差が出る。
- 補正の有無と範囲を `Docs/Notes/debug-views-brdf.md` に書く。
