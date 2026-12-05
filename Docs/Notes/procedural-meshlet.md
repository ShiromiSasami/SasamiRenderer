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

# Phong テッセレーションを AS/MS で行う経路 (render.tessellation 2)

依頼 (20260829-todo165) の回答は「既存の Phong テッセレーション (HS/DS) を AS/MS で行う経路を作り、HS/DS 版と画像を比べる」。
2026-12-05 に実装した。

## 先行事例と、ここで使ったもの

- Boubekeur & Alexa 2008 "Phong Tessellation": 曲面の式は既存の `Tessellation_DS.hlsl` と同じ (`PhongProject`、α = 0.65)。
- D3D12MeshShaders サンプルの AS の形 (1 スレッド 1 単位で判定し、残りを payload に積んで `DispatchMesh` を 1 回) は
  procmesh と同じ。メッシュシェーダーでテッセレーションを置き換える既存の実装は、今回は調べていない (未確認)。
- 当てはまらないこと: ハードウェアの `fractional_odd` 分割は再現していない。MS は均一な重心座標格子で切る (下記)。

## 実装

- 切り替え: `render.tessellation <0|1|2>`。2 にすると `RenderSettings::tessellationMeshShader` が立ち、GBuffer パスの
  不透明描画が `ClusterDrawSubmitter::DrawPhongTessellation` へ移る。PSO が無ければ HS/DS で描く。影、スキニング、
  ワイヤーフレームとパッチ色 (`render.tess*`) は 1 と同じ HS/DS のまま。
- シェーダー: `Shaders/Raster/Geometry/MeshShader/PhongTessMeshlet_AS.hlsl` / `_MS.hlsl` / `_Common.hlsli`。
  距離 LOD (5 m 未満は 8、15 m 未満は 2、それ以上は捨てる) と画面外判定は `Shared/Common/PhongTessellation.hlsli` に移し、
  `Tessellation_HS.hlsl` と共有した。PS は `MeshShaderGBuffer_PS.hlsl`。
- バインド: メッシュシェーダーの root signature をそのまま使い、t1 に頂点バッファ、t2 にインデックスバッファ (R32) を入れる。
  AS も読むので、root [1][2] の可視範囲を MESH から ALL に広げた。DrawCB の clusterCount は三角形数。
- AS: 1 スレッド 1 入力三角形。画面外なら捨て、辺ごとに中点の距離から係数を決める (HS と同じ)。係数が 1 つでも 0 なら捨てる
  (ハードウェアと同じ)。残りを payload (三角形番号と 3 辺の係数) に積む。
- MS: 1 グループ 1 入力三角形。N = 3 辺の係数の最大値として、N x N 個の小三角形 (最大 64) に切り、格子点を Phong 曲面へ動かす。
  係数 f < N の辺は、f 分割の点の間を直線で補間して隣の三角形と揃える (procmesh の縁合わせと同じ考え方)。辺は小さい頂点番号の
  側から辿り、`precise` で両側の値を揃える。法線は `Tessellation_GS.hlsl` と同じく面法線へ 0.3 寄せる。
- デバッグ: `render.clusterdebug 1` で入力三角形ごと、`2` で N ごとに色を付ける。
- camera CB は 1 枠を `RendererCameraBudget.cpp` で常に予約する。

## 制限 (未対応)

- DX12 のメッシュシェーダー対応 GPU だけ (DX12 専用の負債)。PSO が無いときは HS/DS で描く作りだが、DX12 以外では試していない。
- 分割の形が HS/DS と違う (`fractional_odd` に対して均一格子)。そのため画像は一致しない。
- 1 入力三角形に 1 MS グループを使う。係数 2 の三角形は 64 スレッド中 4 スレッドしか働かず、効率が悪い。
- HS は CPU で掛けた `u_mvp`、AS は model と viewProj を順に掛けるので、5 m / 15 m のちょうど境目で係数が食い違う可能性がある (未観測)。
- GPU が書く間接引数で描く item (`MeshBuffer::GPUItem::indirectArgs`)、インデックスの無い item、`DispatchMesh` の
  1 行 (65535 グループ) に収まらない 4,194,240 三角形を超える item は AS/MS で描けない。対象の item に 1 つでもあれば、
  パス全体を HS/DS で描く (exe.log に `PhongTessMeshlet not used` を 1 回出す)。
- UI でテッセレーションを切り替える (`SetUseTessellation`) と 2 は解除され、HS/DS になる。
- インデックスが頂点数を超えていても、AS/MS は範囲を確かめずに頂点バッファを読む (root SRV なので境界が無い)。
  読み込み側でもインデックスを頂点数と照合していない (未対応)。
- 影は HS/DS の影経路のまま。`render.meshshader 1` のときは、HS/DS 版と同じく dynamic-vertex の item だけが対象になる。
- 確認: `python .claude/scenarios/phong-tess-meshlet.py` (dxc `-WX`、PBRApp Debug/Release ビルド、Debug + D3D12 debug layer で
  0/1/2 の画像差分)。2026-12-05 に PASS。Sponza の回廊 (`camera.setTarget -9 2 0`、`setYawPitch 1.5708 0.05`) で
  2 と 1 の changed>8 は 0.71〜0.77 %。`clusterdebug 1` に切り替えると 20 % 以上変わる (HS/DS に戻っていれば変わらない)。どちらも 15 m より先を捨てるので奥の壁が消え、空が見える (0 との差はここが大きい)。
  回廊のキャラクターはアニメーションで動くため、同じ設定で撮り直しても 0.2〜0.7 % 変わる。シナリオは 1.5 % まで許す。
