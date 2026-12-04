# 増幅シェーダーによるプロシージャルなメッシュレット生成

依頼 (20260829-todo148) は、CPU 側にメッシュを持たず、GPU 上で生成した頂点からメッシュレットを組むこと。
スキニング後の再生成は対象外 (ユーザー判断)。2026-12-04 に地形 1 種で実装した。

## 先行事例と、ここで使ったもの

- Microsoft DirectX-Graphics-Samples の D3D12MeshShaders (MeshletCull など): AS が 1 スレッド 1 単位でカリングし、
  残った分だけ payload に積んで `DispatchMesh` を 1 回呼ぶ。この形をそのまま使った。
- Strugar 2009 "Continuous Distance-Dependent Level of Detail for Rendering Heightmaps" (CDLOD): 距離で決めた
  格子の細かさを 2 のべき乗で変える地形 LOD。ここではタイル格子を平らに並べ、境目はジオモーフではなく縁合わせで閉じる (下記)。
- 当てはまらない、または未確認のこと: ハードウェアテッセレーションや GPU で頂点バッファを書き出す方式 (compute で生成して
  既存のクラスタ経路に流す) は採っていない。生成した頂点はメッシュシェーダーの出力にしか存在しない。

## 実装

- 切り替え: `render.procmesh <0|1>` (既定 0、`RenderSettings::proceduralMeshletEnabled`)。原点を中心に 4 m のタイルを
  64 x 64 枚 (256 m 四方)、高さ 0〜6 m の地形を描く。数値は `RendererPassServices.cpp` の `DrawProcedural(in, 64u, 4.0f)`。
- シェーダー: `Shaders/Raster/Geometry/MeshShader/ProceduralMeshlet_AS.hlsl` / `_MS.hlsl` / `_Common.hlsli`。
  PS は仮想ジオメトリと同じ `MeshShaderGBuffer_PS.hlsl`。root signature もメッシュシェーダー経路のものを使い、
  DrawCB (b1) の model に配置、clusterCount にタイル数、groupOffset に 1 辺のタイル数を入れる。
  読むバッファは無いが、root SRV [0][1][2][9][10] には未設定を残さないため camera CB のアドレスを入れている。
- AS: 1 スレッド 1 タイル。タイル中心までの距離から、1 quad が約 12 px になる細かさを選び、レベル L (0〜2) で
  タイルを (1 << L)^2 個のメッシュレットに分ける。各メッシュレットの境界球をフラスタムで落とし、残りを payload
  (タイル番号 20 bit、タイル内番号 4 bit、レベル 2 bit) に積む。
- MS: 1 グループ 1 メッシュレット。9 x 9 頂点を高さ関数 (正弦波 3 つの和) から作り、8 x 8 quad = 128 三角形を出す。
  法線は高さ関数の解析的な勾配から作る。色は高さで草と岩を混ぜた頂点色。巻き順は上から見て時計回り。
- 縁合わせ: 隣のタイルが粗いレベルのとき、境目の頂点を隣の 2 頂点を結ぶ線分の上に移す。レベルが 2 のべき乗なので
  隣の頂点はこちらの頂点でもあり、高さは同じ入力から同じ式で求まる。隣のレベルは MS が `ProcTileLevel` で計算し直す
  (AS と同じ関数。`precise` で両ステージの値を揃えている)。
- 描画場所: `MeshShaderRenderPass` (OpaqueGBuffer の後)。`render.meshshader 0` でも描く。camera CB は 2 枠を
  `RendererCameraBudget.cpp` で常に予約する。
- デバッグ: `render.clusterdebug 1` でメッシュレットごと、`2` で LOD レベルごとに色を付ける。

## 制限 (未対応)

- DX12 のメッシュシェーダー対応 GPU だけ。DX11 / Vulkan / OpenGL には無い (DX12 専用の負債)。
- GBuffer だけで、影を落とさない (シャドウ用 AS/MS を作っていない)。GPU 駆動の間接描画やオクルージョンカリングも通らない。
- 地形の位置・大きさ・高さ関数は固定。シーンのジオメトリと重なっても調整しない。
- レベル選択が閾値ちょうどで AS と MS で食い違うと、その境目に細い隙間が出る可能性がある (未観測)。
- PBRApp (Bistro) では地形が建物と重なる。頂点色の草色は照明で白っぽく見える。
- 確認: `python -I .claude/scenarios/procedural-meshlet-terrain.py` (dxc `-WX`、PBRApp Debug/Release ビルド、
  Debug + D3D12 debug layer で on/off の画像差分)。2026-12-04 に PASS。高さ 10 m からの `clusterdebug 2` の画像で、
  レベル 2/1/0 の帯が距離の順に並び、境目に裂け目が見えないことを目で確かめた。
- `clusterdebug 2` で MS が渡す値はレベル + 1 (`ClusterDebugColor(0)` が黒になるため)。
