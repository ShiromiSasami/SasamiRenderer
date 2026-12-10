---
title: マルチスキャッタのエネルギー補正を IBL の有無から切り離す
status: todo
agent: any
model: 
auto: false
priority: 2
created: 2026-12-06
updated: 2026-12-10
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

## プラン (2026-12-10、承認待ち)
着手時の確認では未着手だった。`SpecularEnergyCompensation` は今も `u_iblParams.x <= 0.5` で 1 を返す
(`Shaders/Raster/Lighting/PBR/PBR_SpecularIbl.hlsli:15`)。呼び出し元はラスタの Deferred
(`DeferredLighting_PS.hlsl:343`) と Forward (`CookTorranceGGX_PS.hlsl:243`) の 2 か所で、直接光・エリアライトは
`s.specularEnergyCompensation` を通して同じ値を使う (`PBR_DirectLighting.hlsli:176,225`、`PBR_AreaLight.hlsli:148`)。

E の出し方の候補は 3 つある。
- A. LUT を IBL と別に常に作り、全経路で束ねる。LUT は height-correlated Smith で積分しており
  (`RendererMathUtility.cpp:281-292`)、直接光の BRDF と一致する。ただし今の LUT は `IblSystem` が IBL と一緒にしか作らず
  (`IblSystem.cpp:216-232`)、DXR・ネイティブ 3 バックエンド・SWRT にはスロットが無いので、束ねる先が 6 経路に増える。
- B. 既存の `EnvBrdfApprox` (Karis 2014、`PBR_IBL.hlsli:37`) の A+B を E に使う。テクスチャが要らず、全経路で同じ関数を
  include すればよい。ただし Karis の式は UE4 の LUT (separable Smith-Schlick) へのフィットで、このプロジェクトの
  height-correlated の LUT とはずれる。
- C. このプロジェクトの LUT の E = A+B に合わせた小さな解析フィット (NdotV と roughness の 2 変数の有理式か多項式) を作り、
  全経路で共有の hlsli 関数にする。フィットの係数は `GenerateBrdfLut` の出力から求め、LUT との最大誤差を selftest で測って
  ノートに残す。テクスチャが要らない点は B と同じで、値は A に近い。

推奨は C。進め方は次のとおり (1 セッションに収まらなければ段に分ける)。
1. 段 1: E のフィット関数を共有 hlsli (例 `Shaders/Common/` か PBR_BRDF.hlsli の隣) に置き、CPU 版を
   `RendererMathUtility` に置く。LUT との誤差を測る selftest コマンドを足す。
2. 段 2: `SpecularEnergyCompensation` を IBL の有無から切り離してフィット関数を使う。IBL のスペキュラは今までどおり LUT の
   A/B を使う。on/off は `render.multiscatter 0|1` (既定 1) を LightCB の空きビットで渡す。PBRApp で on/off の imgdiff を取る。
3. 段 3: DXR の `EvaluateBrdf`、`NativePbr.hlsli` の `EvaluatePbr`、SWRT のヒット点に同じ関数を掛ける。
4. 段 4: `Docs/Notes/debug-views-brdf.md` に補正の範囲 (どの経路、どの光) と誤差を書く。

未確認: SWRT のヒット点シェーディングが GPU シェーダか CPU か、ネイティブ側に LightCB 相当の空きビットがあるか。

## 判断してほしいこと
### マルチスキャッタ補正の E (方向アルベド) をどう出しますか
- [x] C: このプロジェクトの LUT に合わせた解析フィットを全経路で共有する (推奨)
- [ ] A: BRDF LUT を IBL と別に常に作り、ラスタ・DXR・ネイティブ・SWRT すべてに束ねる
- [ ] B: 既存の EnvBrdfApprox (Karis 2014) の A+B をそのまま使い、LUT との誤差をノートに書く
- [ ] 今は進めない

### 補正の既定値はどうしますか
- [x] 既定で on にし、`render.multiscatter 0` で切れるようにする (粗い金属が明るくなる)
- [ ] 既定は off にし、imgdiff で確かめてから on にするかを別に決める

## 回答 (2026-12-10 16:50、Work Hub から)

- マルチスキャッタ補正の E (方向アルベド) をどう出しますか: C: このプロジェクトの LUT に合わせた解析フィットを全経路で共有する (推奨)
- 補正の既定値はどうしますか: 既定で on にし、`render.multiscatter 0` で切れるようにする (粗い金属が明るくなる)

方向アルベドの件だけど、ちょっと上のやつ、詳細がわからないから、もう少しまとめて。俺と相談しようし。
