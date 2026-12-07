# 3D ガウシアンスプラッティング (読み込みと描画)

3D Gaussian Splatting (Kerbl et al. 2023) で学習したシーンの `.ply` を読み込み、SceneColor に半透明で描く (タスク 20261111-gaussian-splat-load)。
対応形式は INRIA 実装が出力する binary_little_endian の `.ply` だけで、DX12 専用で始めた (どちらもタスクの回答で承認)。
シーンは大きい (数百 MB〜1 GB 超) ので `Assets/` には置かず、コマンドで外部パスを渡す。

## 構成

- `Source/Renderer/Particles/GaussianSplatCloud.{h,cpp}`: CPU 側。`.ply` の読み込みと変換、SH の評価 (GPU の双子)、back-to-front の基数ソート、selftest。
- `Source/Renderer/Passes/Particles/GaussianSplatRenderPass.{h,cpp}` と `Shaders/Particles/GaussianSplat_{VS,PS}.hlsl`: 描画。タグは `GaussianSplats` で、Particles の後 (無ければ Skybox、Lighting の後) に入る。
- `RenderEngine::SetGaussianSplats / ClearGaussianSplats / GetGaussianSplatStats`。ソートは `RendererPassServices.cpp` のフレーム準備 (流体やパーティクルの PrepareFrame と同じ所) で呼ぶ。
- `Source/Application/Debug/RemoteControl/DebugSplatCommands.{h,cpp}`: `splat` コマンド。

## 読み込みと変換

- ヘッダーの vertex 要素の float プロパティを名前で引く。法線など使わないプロパティは読み飛ばす。vertex 以外の要素が先にある、float 以外の型、ascii 形式は断る。
- opacity は sigmoid、scale は exp、rot は (w, x, y, z) として正規化する。長さ 0 の四元数は単位回転にする。
- 3D 共分散は Σ = R S Sᵀ Rᵀ を 6 成分 (xx xy xz yy yz zz) で持つ。
- 座標系: 元データは COLMAP 由来の右手系で y が下向き。y を反転すると、エンジンの左手系 +y 上 (`view-projection.md`) になる。位置は y を反転し、共分散は F Σ F (F = diag(1,-1,1)) なので xy と yz の符号を反転する。
- SH は元データの座標系のまま持ち、評価するときに視線方向の y を戻す。f_rest はチャンネルごとに並ぶ (R の全係数、G、B) ので、係数ごとの RGB に並べ替える。`sh=0..3` で上の次数を捨てられる。

## 描画

- 頂点バッファは使わず、インスタンス 1 つ = スプラット 1 つ、4 頂点の TriangleStrip で描く。VS が `order[SV_InstanceID]` を引く。
- EWA (Zwicker et al. 2001、論文の式 5): NDC の world 位置に対するヤコビアンを、行優先の viewProj から直接作る (d(clip.x/clip.w)/dp = (col_x·w − clip.x·col_w)/w²)。これをピクセルに換算し、J Σ Jᵀ の対角に 0.3 px² を足す (参照実装と同じローパス)。
- 2×2 共分散の固有ベクトルに沿って ±3σ の四角形を張り、PS で alpha = opacity·exp(−|d|²/2) (上限 0.99、1/255 未満は捨てる) を出す。合成は over (src alpha, 1 − src alpha) で、アルファチャンネルは残す (KeepDest)。
- 深度は reverse-Z の GreaterEqual でテストだけ行い、書かない。不透明メッシュの手前と奥を正しく分けるが、スプラット同士はソート順だけで決まる。
- 視点の後ろ (w ≤ 0) と画面から 1.3 倍以上外れた中心は、VS で深度範囲外に送って捨てる。
- 色は SH + 0.5 を 0 で切り、sRGB からリニアに直して HDR の SceneColor に書く。

## ソート

- CPU の LSD 基数ソート (8 bit × 4 パス) で、キーは clip w (ビュー深度) の float を順序付きの uint にして反転したもの。
- ジッターの無い PV (`GetUnjitteredPV`) が前回と変わったフレームだけソートする。TAA のジッターだけでは並べ替えない。
- 結果は CpuToGpu の 4 本のリングに書く。新しいフレームは次のスロットを使うので、GPU が読んでいる途中のスロットは上書きしない (同時に動くフレームは 3 つまでと仮定)。

## コマンド

- `splat [info]`: state (empty / loading / loaded)、count、sh、fileSh、loadMs、uploadMs、sortMs (最後のソート)、sorts、inGraph、bounds、path。読み込みが終わっていれば、この呼び出しで GPU に上げる。
- `splat load <path.ply> [sh=0..3]`: ワーカースレッドで読み込みを始めてすぐ返す (デバッグコマンドの 5 秒制限のため)。パスに空白があってもよい。`splat info` で完了を待つ。
- `splat off`: 解放する。`splat selftest`: 一時フォルダに小さい `.ply` を書いて、読み込み・変換・SH 評価・ソートを確かめる。
- GPU 時間は `render.gputime` の `GaussianSplats_<n>` に出る。

## 確認

- `python -I .claude/scenarios/gaussian-splat-load.py [--ply <学習済みシーン.ply>]`: selftest、合成した `.ply` (次数 3、4096 点) の読み込み、ソート、GPU 時間、エラー応答、off。`--ply` を付けると、実シーンも読み込んで数値を出す。bounds の真上から見下ろした on / off のスクリーンショットを Build/tmp/ に保存し、両者が違うことだけを判定する。見た目の良し悪しは目で見る。

## 計測 (2026-12-07、PBRApp Release、合成データ)

実シーンではなく、シナリオの合成データと、numpy で作った 100 万点の一様乱数の .ply (SH 3、248 MB、`Build/tmp` に置いて消した) で測った。

| 点数 | loadMs (ワーカー) | uploadMs (`splat info`) | sortMs (1 回) | GaussianSplats の GPU 時間 |
|------|------|------|------|------|
| 4,096 | 1〜8 | 6〜9 | 0.07 | 0.008 ms |
| 1,000,000 | 243〜828 | 130〜208 | 12.7〜22.0 | 1.26〜1.29 ms |

アップロードはメインスレッドで行うが、100 万点で 0.2 秒程度なので、数百万点でもデバッグコマンドの 5 秒制限には収まる見込み (未計測)。
上から見下ろした on / off の画像で、PBRApp の中庭にスプラットが出て、不透明メッシュとの前後関係が取れていることを目で確かめた。

## 負債と未確認

- DX12 専用 (負債)。バッファをインライン SRV で渡すので `GetRhiBufferGpuAddress` が要り、他のバックエンドでは `SetGaussianSplats` がエラーを返す。
- ソートは CPU。合成データの 100 万点で 1 回 13〜22 ms かかり、カメラが動く間はそのぶんフレームが遅れる。GPU の基数ソート (UnityGaussianSplatting の構成など) が次の候補。
- 元のビューアは sRGB の値をそのまま画面に出すが、ここではリニアにしてからトーンマップと露出を通す。そのため明るさとコントラストは元と一致しない。
- 学習済みの実シーンと元のビューアの見比べは、まだしていない (2026-12-07 時点)。
- 半透明メッシュ (Transparent* パス) は GaussianSplats より後に描かれ、スプラットの深度を知らない。PBRApp では中央のウサギがスプラットの上に重なって見えた (原因はこの順序と推測、未確認)。
- 別のシーンへの置き換えで GPU バッファの確保に失敗すると、前のスプラットも解放されて空になる (`SetSplats` が先に Release する)。
- パスの並びに Particles / Skybox / Lighting がどれも無いと、アップロードはするが `splat info` が ERR を返して描かない。
- `.splat` / `.spz` は未対応。描画はシーンの他のオブジェクトと同じワールド座標で、位置や向きを変える手段はまだ無い。
