# プロシージャル配置 (scene.scatter / scene.spline / scene.place)

1 つの StaticModel にインスタンス行列を並べて配置する。生成はエディット時に行い、`scene.save` が `[instance]` 節としてシーンへ書き出す (読み込みは `ApplicationCoreScene.cpp` の `ParseInstanceTransform`)。
配置コードは `Source/Application/Placement/` にあり、モデルもファイルも知らない純粋な関数として書いている。

| コマンド | 決め方 | 実装 |
|----------|--------|------|
| `scene.scatter` | 密度マップの棄却サンプリング (最小間隔なし) | `InstanceScatter.cpp` |
| `scene.spline` | centripetal Catmull-Rom に沿って等間隔 | `SplinePlacement.cpp` |
| `scene.place` | ポアソンディスク + ルール (密度・吸着・高さ・斜面・法線への傾け) | `RuleScatter.cpp` |

## scene.place (2026-12-05)

```
scene.place <model> <obj|gltf|fbx> <minX> <minZ> <maxX> <maxZ> <spacing> [density=<image>] [seed=N] [snap=0|1] [y=Y]
            [slopeMax=deg] [heightMin=Y] [heightMax=Y] [align=0..1] [scaleMin=S] [scaleMax=S] [uniformScale=S] [maxCount=N]
scene.place selftest
```

1. `PoissonDiskPoints` が矩形に点を打つ。Bridson 2007 ("Fast Poisson Disk Sampling in Arbitrary Dimensions") のとおり、セル幅 spacing/√2 の格子と 1 点あたり k=30 の候補を使う。どの 2 点も spacing 以上離れる。maxCount (既定 1000 万) で打ち切られなければ、矩形のどこからも 2×spacing 以内に点がある。格子が 64M セルを超える指定は ERR にする。seed は 0〜4294967295 の整数で受ける。
2. `ApplyPlacementRules` が点ごとに残すかを決め、行列にする。順に、密度マップ (R / 255 の確率で残す、画像の上端が minZ)、吸着 (snap=1)、高さの範囲、斜面の上限で判定する。
3. snap=1 のときは、コマンド時点で読み込み済みの静的モデル全部から `TriangleBvh` を作り、`TriangleBvh::RaycastDown` で真下の一番高い面を取る。新しいモデルは BVH を作った後に生えるので、今回の配置同士には乗らない。前に置いたインスタンスには乗る。
4. align は 0 で直立、1 でモデルの +Y を面の法線に合わせる。中間は +Y と法線の線形補間を正規化した向きになる。

点ごとに乱数を 3 つ (密度、ヨー、スケール) 必ず引くので、ルールを 1 つ変えても残った点のヨーとスケールは変わらない。同じ引数とシードなら同じ配置になる。
返答の `rejected density= nosurface= height= slope=` は、それぞれのルールで落ちた点の数を表す。

## 描画経路

インスタンスは `MeshComponent::BuildRenderProxies` で 1 インスタンス 1 RenderProxy に展開される。どのプロキシも同じ `Mesh` の shared_ptr を指す。
`SceneSubmitter` はメッシュをポインタで共有する (`SceneSubmitter.cpp` の `meshByPointer`) ので、仮想ジオメトリ (render.meshshader 1) のクラスタ DAG はメッシュ 1 つにつき 1 回だけ作られ、インスタンスはその DAG を参照するアイテムになる。
インスタンスごとの CPU 側コスト (プロキシとアイテム) はインスタンス数に比例する。10 万を超える数で計測はしていない。

## 確認

- `python -I .claude/scenarios/procedural-placement.py [--build]`: CrowdApp Release を起動し、selftest (14 項目) と、配置・同じシードでの再現・存在しない密度画像の ERR・snap の件数を確かめる。2026-12-05 に PASS。selftest は OK checks=14、Bunny を -10..10 に spacing 1.5 で置くと 120 体、snap=1 slopeMax=30 でも 120 体残った。snap の ms= は BVH 構築込みで約 519 ms (CrowdApp の既定シーン + 先に置いたうさぎ 240 体)。
- 既知の制限: snap=1 はコマンドのたびに全静的モデルの全インスタンスを三角形に展開して BVH を作り直す (配置矩形で絞らない)。インスタンスが多いシーンでは重く、`ms=` に BVH 構築も含めて返す。XZ への投影面積が 1e-12 以下のほぼ垂直な三角形には当たらない。density の画像は `scene.scatter` と同じくパスや大きさを制限しない (デバッグ制御は既定で無効)。
- 未確認: 吸着した結果の見た目 (スクリーンショット)、Debug ビルドでの実行、斜面のある地形モデルでの吸着、`scene.save` → 読み込みでの往復。

## 未実装

- エディタ UI からの操作。今はデバッグコマンドだけ (CrowdApp の Instances タブは scatter と spline のみ)。
- 配置対象ごとの設定 (群衆の兵士、建物どうしの間隔、種ごとの最小距離)。今は 1 回のコマンドで 1 モデルを置く。種を混ぜるときは、前の配置を snap で避ける仕組みがないので、別コマンドで重なりうる。
- スプラインと Poisson の組み合わせ (スプラインの帯の中だけに散布する)。
