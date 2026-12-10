---
title: 3D ガウシアンスプラッティングのデータ読み込みと描画を追加する
status: done
agent: claude
model: claude-opus-5-5
auto: false
priority: 2
created: 2026-11-11
updated: 2026-12-07
source: Work Hub 2026-11-11
---

## 判断してほしいこと
- 対応する形式 (`.ply` だけで始めるか、`.splat` / `.spz` も含めるか)。
- DX12 専用で始めてよいか (DX12-only の負債になる)。
- アセットの置き場所 (`Assets/` か、大きい場合は外部パス指定か)。

## 背景

3D Gaussian Splatting (Kerbl, Kopanas, Leimkühler & Drettakis, SIGGRAPH 2023) で作られたシーンを読み込み、
このレンダラーで表示できるようにする。活用先のサンプルアプリは `20261111-gaussian-splat-app.md` で扱う。
2026-11-11 時点でリポジトリにスプラット関連の実装は無い (`ParticleSplatGrid` は流体の密度スプラットで別物)。

## やること

1. 読み込み (CPU)
   - INRIA 実装が出力する `.ply` (binary_little_endian: x y z, f_dc_0..2, f_rest_0..44, opacity, scale_0..2, rot_0..3) を読む。
   - 値の変換: opacity は sigmoid、scale は exp、rot は正規化クォータニオン (w,x,y,z の順)。SH は次数 0..3。
   - 座標系の変換 (元データは右手系で y 下向きのことが多い。このエンジンは左手系 +y 上、`ViewProjection.h`)。
   - `.splat` (antimatter15 形式, 32 B/点) と `.spz` (Niantic, gzip + 量子化) は候補。対応範囲は着手時に決める。
2. 描画 (DX12 から)
   - 各ガウシアンの 3D 共分散 Σ = R S S^T R^T をスクリーンに射影した 2D 共分散 (EWA splatting, Zwicker 2001 / 論文 eq. 5) から
     楕円の quad を作り、深度順に back-to-front で alpha 合成する。
   - ソートは GPU (radix sort) を第一候補にする。最初は CPU ソート + 数フレーム遅れでも可。
   - 合成先は SceneColor (HDR, トーンマップ前)。不透明メッシュとは深度テストで前後関係を取る。
3. デバッグコマンド: `splat load <path> | info | off | selftest` のような形 (名前は着手時に決める)。

## 完了条件

- 公開されている学習済みシーン 1 つ (INRIA 配布の `.ply` など) を読み込み、元実装のビューアと見比べて大きく崩れていない画像が出る。
- selftest で読み込みと変換 (sigmoid / exp / クォータニオン / SH 評価) を確認できる。
- 点数、読み込み時間、ソートと描画の GPU 時間を記録する。

## 参照候補 (着手時に読む)

- Kerbl et al. 2023 "3D Gaussian Splatting for Real-Time Radiance Field Rendering" (論文と公式実装。公式実装は非商用ライセンスなので設計参照のみ)
- Zwicker et al. 2001 "EWA Volume Splatting"
- UnityGaussianSplatting (aras-p, MIT) の GPU ソートと描画の構成
- SPZ 形式 (nianticlabs/spz, MIT)

## 未確認・判断が要る点

- どの形式まで対応するか (`.ply` だけで始めるか)。
- DX12 専用で始めてよいか (他の機能と同じく DX12-only の負債になる)。
- アセットの置き場所 (`Assets/` に入れるか、サイズが大きい場合は外部パス指定にするか)。

## 回答 (2026-12-05 12:14、Work Hub から)

一覧の「承認」で、書かれている内容のまま承認しました

## 実装 (2026-12-07)

回答どおり `.ply` だけ、DX12 専用 (負債)、外部パス指定で実装した。構成と既知の制限は `Docs/Notes/gaussian-splatting.md` にある。

- 読み込みと変換: `Source/Renderer/Particles/GaussianSplatCloud.{h,cpp}` (sigmoid / exp / 正規化クォータニオン / SH 次数 0..3 / y 反転)。
- 描画: `Source/Renderer/Passes/Particles/GaussianSplatRenderPass.{h,cpp}` と `Shaders/Particles/GaussianSplat_{VS,PS}.hlsl`。EWA の楕円 quad を CPU の基数ソート順で SceneColor に合成する。
- コマンド: `splat [info] | load <path> [sh=0..3] | off | selftest` (`Source/Application/Debug/RemoteControl/DebugSplatCommands.cpp`)。
- 合成データでの計測 (PBRApp Release、2026-12-07): 4,096 点で loadMs 1〜8、uploadMs 6〜9、sortMs 0.07、GPU 0.008 ms。100 万点 (一様乱数、SH 3) で loadMs 243〜828、uploadMs 130〜208、sortMs 12.7〜22.0、GPU 1.26 ms。
- 100 万点の合成データを PBRApp の中庭の真上から撮り、`splat off` との差分 (画素の 38%) と見た目で、描画と不透明メッシュとの前後関係を確かめた。
- 完了条件のうち「学習済みの実シーンを元のビューアと見比べる」と、実シーンの点数・時間の記録はまだ。実シーンの .ply が手元に無いため。

## 動作確認

1. `python -I .claude/scenarios/gaussian-splat-load.py` (PBRApp Release を先にビルドしておく。`--build` でビルドも行う)。
   期待: 終了コード 0、最後に `PASS`。selftest (`OK checks=14`)、合成 .ply の読み込み、ソート、`render.gputime` の GaussianSplats、エラー応答、off を確かめる。
2. 実シーン (手作業): INRIA 配布の学習済みシーン (例: https://repo-sam.inria.fr/fungraph/3d-gaussian-splatting/ の pretrained models、`point_cloud/iteration_30000/point_cloud.ply`) を外部フォルダに置き、
   `python -I .claude/scenarios/gaussian-splat-load.py --ply <その .ply>` を流す。
   期待: 終了コード 0。`-- real count=... loadMs=... uploadMs=... sortMs=... gpuMs=...` の行が出る。その数値をこのタスクと `Docs/Notes/gaussian-splatting.md` に書く。
   `-- screenshots` の 2 枚 (bounds の真上から見下ろした on / off) を開き、元のビューアの画像と見比べて形と色の配置が大きく崩れていないことを目で確かめる (明るさはトーンマップの違いでずれてよい)。
   真上からで分かりにくければ、`camera.setTarget` / `camera.setYawPitch` で視点を変えて `debug.screenshot` で撮り直す。

## 動作確認の結果

2026-12-07 (確認のセッション)。

1. `python -u .claude/scenarios/gaussian-splat-load.py --build` → 終了コード 0、`PASS`、ビルド込み 42 秒。
   - PBRApp Release のビルドが通った (`DebugSplatCommands.cpp` は AppFramework.vcxproj に登録済みで、以前の LNK2001 は出ない)。
   - `splat selftest` は `OK checks=14` (手順の期待 13 より 1 項目多い。全項目 OK)。
   - 引数エラー (パス無し、未知のサブコマンド、sh=4)、存在しないファイル (info が cannot open)、合成 .ply の読み込み (SH 3、y 反転した bounds y 0..2)、ソート、`render.gputime` の GaussianSplats、`sh=0` の読み直し、`splat off` がすべて OK。
   - 計測: `count=4096 loadMs=0.92 uploadMs=8.39 sortMs=0.06 gpuMs=0.009216`。
   - WM_CLOSE で終了し、プロセスは残らず、exe.log に `[Exit]` がある。
2. 実シーンは手元に無い (`Build/keep` に .ply 無し) ため流していない。

### ユーザーに確かめてほしいこと
- INRIA 配布の学習済みシーンの `point_cloud.ply` を外部フォルダに置き、`python -I .claude/scenarios/gaussian-splat-load.py --ply <パス>` を流す。
  `-- real count=... loadMs=... uploadMs=... sortMs=... gpuMs=...` の数値をこのタスクと `Docs/Notes/gaussian-splatting.md` に書き、
  `-- screenshots` の on / off 2 枚の PNG を元のビューアの画像と見比べて、形と色の配置が大きく崩れていないかを見る (完了条件の残り 2 つ)。

## 自動実行メモ (2026-12-07 19:57)

本体で実装したまま done になっていたので、動作確認のために verify に戻しました。

## 動作確認の結果 (2 回目)

2026-12-07 (確認のセッション、2 回目)。

1. `python -u .claude/scenarios/gaussian-splat-load.py --build` → 終了コード 0、`PASS`、ビルド込み 24 秒。
   - 流す前に PBRApp が動いていないことを確かめた (CrowdApp が 1 つ動いていたが別アプリ)。
   - ビルド、exe がソースより新しいこと、`splat selftest` の `OK checks=14`、引数エラー 3 種、存在しないファイル、合成 .ply (SH 3、y 反転した bounds y 0..2)、ソート、`render.gputime` の GaussianSplats、`sh=0` の読み直し、`splat off` がすべて OK。
   - 計測: `count=4096 loadMs=1.12 uploadMs=8.31 sortMs=0.05 gpuMs=0.009216` (1 回目とほぼ同じ)。
   - WM_CLOSE で終了し、プロセスは残らず、exe.log に `[Exit]` がある。
2. 実シーンは今回も手元に無い (`Build/keep` に .ply 無し) ため流していない。

### ユーザーに確かめてほしいこと
- 1 回目と同じ。INRIA 配布の学習済みシーンの `point_cloud.ply` で `python -I .claude/scenarios/gaussian-splat-load.py --ply <パス>` を流し、`-- real ...` の数値をこのタスクと `Docs/Notes/gaussian-splatting.md` に書き、`-- screenshots` の on / off 2 枚を元のビューアの画像と見比べる。
