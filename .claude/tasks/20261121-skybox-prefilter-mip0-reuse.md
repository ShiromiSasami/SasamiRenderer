---
title: Skybox 描画に IBL prefilter mip0 を流用する案 (todo191 (c)) の扱いを決める
status: blocked
agent: any
model: 
auto: false
priority: 3
created: 2026-11-21
updated: 2026-12-05
source: 2026-11-21 自動実行 (20260823-todo191 の (c) から分けた)
---
> 2026-11-27 回答: 今は進めない (設計の議論は求めている)。「このプロファイル (空と prefilter) がどういうもので、今回の IBL はどういう時データで、今回とどういう関係があるのか、そこから話し合い」とのこと。

## 背景

20260823-todo191 の (c)「prefilter mip0 を skybox 描画に流用する」を分けたもの ((a)(b) は実装済み)。IBL は使わない方針 (2026-11-01 裁定) なので、この案の価値自体も議論に含める。

## 決まっていること (コード確認と測定、2026-11-25)

- 空のキューブは 1 面 2048^2、RGBA16F、全ミップで約 268 MB (`Source/Renderer/Scene/Skybox.cpp`)。GPU で生成 (`m_cubemapGenerator.Generate`)。
- IBL の prefilter キューブは mip0 が 64^2、4 ミップで約 0.26 MB (`Source/Renderer/Scene/IblSystem.cpp`)。CPU 生成で、1 テクセル 16〜19 us。
- そのまま共用すると、空が 64^2 相当にぼける (空を prefilter に合わせる場合)。prefilter を 2048^2 にする場合、CPU のままでは全ミップで 1 スレッド約 9〜11 分 (推定) で現実的でない。やるなら GPU 生成が要る (`AtmospherePrefilter_CS` を `ReflectionProbeCubeFilter` が流用している)。
- 共用で浮くメモリは prefilter 側の約 0.26 MB だけで、メモリの得はほぼ無い。
- 得られるのは低 roughness の反射の解像度。ミップと roughness の対応がシェーダ側 (maxMip) も含めて変わる。SWRT が読む CPU コピー (`m_cpuPrefilterSubresources`) の扱いは未確認。GPU 生成時の時間は未測定。
- AtmosphereSky (CinemaApp) は別経路 (`Skybox::RecordAtmosphereSky`) で、この話は当てはまらない。

## 残り

- ユーザーとの設計の議論 (空と prefilter のデータの関係から)。それまで実装しない。blocked。
