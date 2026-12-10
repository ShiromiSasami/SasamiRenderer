---
title: "SasamiRenderer.vcxproj.filters に Shaders の 39 項目が無い"
status: done
agent: claude
model: claude-opus-5-5
auto: false
priority: 3
created: 2026-12-04
updated: 2026-12-05
source: 20261201-nativetools-compile-move の作業中に見つけた
---

> 2026-12-05 棚卸し: 実装済みのため完了。根拠: コミット 8458e90、`.claude/scenarios/nativetools-compile-layout.py` が PASS。

## 背景
2026-12-04、`.claude/scenarios/nativetools-compile-layout.py` で vcxproj と .filters の項目を比べたところ、
`SasamiRenderer.vcxproj` にあって `.filters` に無い項目が 39 件あった。どれも `Shaders\` の下で、ファイルは実在する。
- CustomBuild 18 件: `Shaders\Compute\Sky\Atmosphere*_CS.hlsl`、`SkyCubemap*_CS.hlsl`、`Shaders\Effects\PostProcess\` の FXAA・LensFlare*・LightShaft・MotionVector・Watercolor
- None 21 件: `Shaders\Native\Dx11\*`、`Shaders\Fluid\ParticleVolume*`・`SmokeVolume*`、`Shaders\Compute\Fluid\IsoSurfaceMT_CS.hlsl` など
ビルドには影響しない (Solution Explorer のフォルダ表示だけ)。`Source\` の項目は全プロジェクトで一致している。

## やること
- 39 件を `.filters` に足す (Filter は同じフォルダの既存項目に合わせる)。

## 完了条件
- vcxproj と .filters の項目の差が 0 件になる (nativetools-compile-layout.py の比較から `Source\` の絞り込みを外して確かめる)。

## 対応 (2026-12-05 自動実行)
- 着手時の差は 39 件ではなく 41 件だった (`Shaders\Particles\FireworkSprite_{VS,PS}.hlsl`、`Shaders\Raster\Lighting\Shadow\ShadowDepth_VS.hlsl`、`Shaders\Backend\Native\NativeSky.hlsl` などが増えていた)。
- `SasamiRenderer.vcxproj.filters` の末尾に ItemGroup を 1 つ足し、41 件を載せた。Filter は同じフォルダの既存項目に合わせた
  (Effects\PostProcess、Fluid、Particles、Backend\Native、Raster\Lighting\Shadow。`Native\Dx11` は既存項目と同じく Filter なし)。
  `Shaders\Compute\Sky` には既存項目が無いので `Shader Files\Effects\Sky` にした。
- `.claude/scenarios/nativetools-compile-layout.py` の比較を `Source\` と `Shaders\` に広げた (ワイルドカード項目 `Shaders\**\*.hlsl` は除く)。
  古いパスの検索から `.claude/scenarios/LEARNINGS.md` を外した (古いパスを読み替えの案内として書いているため)。

## 動作確認
- `python -I .claude/scenarios/nativetools-compile-layout.py` が終了コード 0 (PASS)。2026-12-05 に流して通った。
- Visual Studio で SasamiRenderer プロジェクトを開き、Solution Explorer の Shader Files\Effects\Sky などに足した .hlsl が並ぶこと (見た目だけなので任意)。
