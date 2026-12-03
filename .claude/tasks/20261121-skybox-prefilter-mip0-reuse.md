---
title: Skybox 描画に IBL prefilter mip0 を流用する案 (todo191 (c)) の扱いを決める
status: blocked
agent: any
model: 
auto: false
priority: 3
created: 2026-11-21
updated: 2026-11-27
source: 2026-11-21 自動実行 (20260823-todo191 の (c) から分けた)
---

20260823-todo191 の回答では (c)「prefilter mip0 を skybox 描画に流用する」も選ばれていた。
実装前にコードを読んだところ、そのまま流用すると空の解像度が大きく下がるので、(a)(b) だけを実装してこちらに分けた。

- Skybox 描画用のキューブは 1 面 2048^2、RGBA16F、全ミップ付き (`Source/Renderer/Scene/Skybox.cpp` の UploadHdrSkyboxTexture、`skyFaceSize = 2048`)。
- IBL の prefilter キューブは mip0 が 1 面 64^2 (`Source/Renderer/Scene/IblSystem.cpp:190`, `:226` の `prefilterSize = 64`)。
- prefilter mip0 を空に使うと、背景の空が 64^2 相当にぼける。メモリは skybox キューブ (~270 MB、Skybox.cpp のコメント) が浮く。
- 逆向き (prefilter を 2048^2 から作り、mip0 を空と共用する) にすると、GGX プレフィルタの計算量とキューブの大きさが増える。どの程度かは測っていない。
- AtmosphereSky を使うアプリ (CinemaApp) は別経路で、この話は当てはまらない (`Skybox::RecordAtmosphereSky`)。

## 前回の質問 (2026-11-21、回答済み)

Skybox 描画と prefilter キューブの共用をどうしますか。選んだのは「prefilter の mip0 を 2048^2 にして空と共用する (計算量とメモリを測ってから決める)」。

## 前回の回答 (2026-11-23 01:09、Work Hub から)

- Skybox 描画と prefilter キューブの共用をどうしますか: prefilter の mip0 を 2048^2 にして空と共用する (計算量とメモリを測ってから決める)

## 測定 (2026-11-25 自動実行)

回答の「測ってから決める」に従い、コードは変えずに計算量とメモリを測った。

### 今の作り (コードで確認)

- IBL の prefilter は CPU で作っている。`IblSystem::GenerateHdrIblData` (`IblSystem.cpp:214-232`) が
  `GeneratePrefilterCubemapFromEquirect` (`RendererMathUtility.cpp:502-570`) を 64^2、4 ミップで呼ぶ。
  1 テクセルあたり GGX 重点サンプリングを 128 回行い (`:510`)、roughness はミップ番号 / (ミップ数 - 1) で決まる (`:526`)。
- 空のキューブは GPU で作っている (`Skybox.cpp:615-618` の `m_cubemapGenerator.Generate`、2048^2、全ミップ)。
  CPU 経路はその失敗時の予備だけ。
- `UploadGeneratedIblTextures` も 64 を固定で持つ (`IblSystem.cpp:251`)。SWRT 用の CPU コピーもこの配列から作られる。

### CPU 時間 (計測)

`GeneratePrefilterCubemapFromEquirect` だけを切り出したハーネス (Build/tmp/prefilterbench、/O2、1 スレッド、
入力は 4096x2048 の乱数 equirect。PBRApp の HDR は 4K) で 1 回ずつ測った。CPU は Ryzen 7 5700X (8 コア 16 スレッド)。

| 面のサイズ | ミップ数 | テクセル数 | 時間 | 1 テクセルあたり |
|---|---|---|---|---|
| 64 | 4 | 32,640 | 0.55 s | 16.8 us |
| 128 | 1 | 98,304 | 1.56 s | 15.9 us |
| 256 | 1 | 393,216 | 6.3 s | 16.0 us |
| 512 | 1 | 1,572,864 | 30.0 s | 19.1 us |
| 256 | 9 | 524,286 | 9.1 s | 17.4 us |

時間はテクセル数にほぼ比例する。2048^2 で全 12 ミップを作ると 6 x 2048^2 x 4/3 = 約 3,355 万テクセルで、
1 テクセル 16〜19 us なら 1 スレッドで約 9〜11 分になる (推定)。mip0 を roughness 0 として空のコピーで済ませても、
mip1 以下が約 840 万テクセルあり、1 スレッドで約 2.3〜2.7 分かかる (推定)。16 スレッドに完全に分けられても 10 秒以上は残る (推定、並列化は試していない)。
今の 64^2 x 4 ミップは 0.55 s。

### メモリ (計算)

- 空のキューブ (2048^2、RGBA16F、全ミップ) は 6 x 2048^2 x 8 B x 4/3 = 約 268 MB。
- 今の prefilter (64^2 x 4 ミップ、RGBA16F) は 6 x (64^2 + 32^2 + 16^2 + 8^2) x 8 B = 約 0.26 MB。
- したがって共用して浮くのは prefilter 側の約 0.26 MB だけで、メモリの得はほぼ無い。
  空を prefilter の mip0 に流用する逆向き (空を 64^2 にする) なら 268 MB 浮くが、空がぼける (上の節)。

### 共用すると変わること

- 得られるのは、低い roughness の反射の解像度。12 ミップにすると roughness 0.36 が 128^2 のミップに当たる
  (今は roughness 0.33 が 32^2)。ミップと roughness の対応がシェーダ側 (maxMip) も含めて変わる。
- CPU のまま 2048 にするのは起動時間の面で現実的ではない。やるなら GPU で作る必要がある。
  GPU の GGX プレフィルタは既に `AtmospherePrefilter_CS` があり、`ReflectionProbeCubeFilter` が流用している (AGENTS.md の RP-1)。
  ただし SWRT が読む CPU コピー (`m_cpuPrefilterSubresources`) をどうするかは未確認。
- GPU で作ったときの時間は測っていない。

## 2026-11-26 の回答について (自動実行)

2026-11-26 10:08 の回答には、下の新しい質問ではなく前回の質問の答え (「prefilter の mip0 を 2048^2 にして空と共用する」) が入っていた。
新しい質問の選択肢にはチェックが付いていなかった。Work Hub が本文で最初に見つけた質問 (チェック済みの古い節) を読んだと考えられる (推測)。
古い質問の節を見出しごと書き換え、質問をもう一度出す。

## 判断してほしいこと

### 測定の結果、共用で浮くメモリは約 0.26 MB で、CPU のまま 2048 にすると数分かかります。どうしますか
- [ ] 共用しない (今の 2048^2 の空と 64^2 の prefilter を分けたままにし、このタスクを閉じる)
- [ ] GPU で prefilter を作る経路に移してから共用する (反射の解像度は上がる。新しいタスクとして分ける)
- [x] 今は進めない

## 回答 (2026-11-27 09:11、Work Hub から)

- 測定の結果、共用で浮くメモリは約 0.26 MB で、CPU のまま 2048 にすると数分かかります。どうしますか: 今は進めない

設計から練ろう、このプロファイらがどう言うもので、
今回のIBLはどういう時データで今回とどう言う関係があるのか、そこから話し合い
