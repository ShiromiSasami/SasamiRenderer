---
title: "エリアライトの残り (フォワード / ネイティブ、ディスク形状、影)"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-09
updated: 2026-12-09
source: "2026-12-09 既存タスクのまとめ直し (元 3 件、定義は archive/merge-20261209.json)"
---
## 背景
同じ種類の未完タスク 3 件を、2026-12-09 に 1 つのタスクの段としてまとめた (1 件ごとに実装と確認のセッションを使っていたため)。元のファイルは done にして残し、`## 統合` にここを書いてある。

## 進め方
- 段はたがいに独立です。priority の高い段から、どの順で進めてもかまいません。
- Work Hub の「段のあるタスク」の決まりのとおり、1 回のセッションで 3 段まで進め、確認は区切りで 1 回にする。
- 済んだ段は、見出しの末尾に「(済み YYYY-MM-DD)」と書き、`## 動作確認` にその段の結果を書く。
- 段の本文に「着手前にユーザーへ確認」や判断待ちの質問があれば、その段は飛ばして次の段に進み、飛ばした段だけが残ったら status を waiting にして質問をまとめる。

## 完了条件
すべての段が、それぞれの本文に書かれた完了条件 (なければ本文のやること) を満たしている。

## 段 1: 面光源 (LTC) を前方経路と DX11 / Vulkan / OpenGL にも入れる
> 元 `20261208-area-light-forward-native.md` (priority 3、auto false、created 2026-12-08、source 20261030-todo045 P3 の続き (DX12 の遅延経路だけで入れたため、マルチバックエンド方針の負債として記録))

`light.area` の長方形・筒は DX12 の `DeferredLighting_PS.hlsl` だけで描かれる (`Docs/Notes/area-lights.md`)。
前方・透明 (`CookTorranceGGX_PS.hlsl`) と、ネイティブ経路 (`Shaders/Native/NativeLighting.hlsli`、OpenGL の GLSL) では描かれない。
ネイティブ経路で点光源がどう描かれているかは未確認 (todo045 の P3 計画時に点光源の処理が見当たらなかった)。

#### やること
- 前方経路: CookTorranceGGX_PS のルートシグネチャに t25 / t26 を足し、`AccumulateAreaLights` を呼ぶ。
- ネイティブ経路: LTC 表 (`Libraries/ltc/LtcGgxTables.h`) と光源のバッファを各バックエンドに載せ、同じ式を呼ぶ。
  点光源がネイティブ経路に無いなら、先にそちらを揃えるかを判断する。
- `area-light-rect-tube.py` を広げるときに、PBRApp の起動を `lib.fresh_session` に入れる (20261206-scenario-settings-ini-restore の残り)。
  今は保存状態から起動するので、ほかのシナリオが同時に PBRApp を起動していると `OSError` で落ちる。設定は終了時に `keep_session` が戻すので、ini には残らない。

#### 完了条件
- 透明物体と各バックエンドで `light.area add rect ...` が画像を変え、`light.area enable 0` で元に戻る (シナリオで画像差を判定。`.claude/scenarios/area-light-rect-tube.py` を引数で広げてよい)。

## 段 2: 円盤の面光源 (楕円 LTC) を足す
> 元 `20261208-area-light-disk.md` (priority 4、auto false、created 2026-12-08、source 20261030-todo045 P3 の段 3c のうち、最初の段で選ばれなかった円盤 (2026-12-07 の回答は長方形と筒))

長方形と筒は `Shaders/Raster/Lighting/PBR/PBR_AreaLight.hlsli` に入った (`Docs/Notes/area-lights.md`)。
円盤は Heitz & Hill 2017 "Real-Time Line- and Disk-Light Shading with LTC" の楕円の積分で足せる。

#### やること
- `AreaLightShape::Disk` を足し、`light.area add disk` を受け付ける。
- 円盤を LTC で変換した楕円の立体角を求める式をシェーダーに足し、`area-light-ltc-math.py` に numpy 版と総当たり積分との比較を足す。

#### 完了条件
- 数式のシナリオで円盤が総当たり積分と合う。
- `area-light-rect-tube.py` (または同等のシナリオ) で円盤が画像を変え、off で戻る。

## 段 3: 面光源の影
> 元 `20261208-area-light-shadows.md` (priority 4、auto false、created 2026-12-08、source 20261030-todo045 P3 の計画で「影は別課題」とした分)

`light.area` の面光源には影が無く、壁の向こうも照らす (`Docs/Notes/area-lights.md`)。

#### やること
- 先行事例 (Heitz らの LTC 論文の影の扱い (影無しの解析解に、レイトレースした影の比率を掛ける)、UE の rect light shadow、PCSS をシャドウマップで近似する方法) から方式を決める計画を書く。
- 方式を決めるときに、DX12 のレイトレース (RTAO / コンタクトシャドウで使っているもの) に頼るか、シャドウマップにするかをユーザーに確かめる。

#### 完了条件
- 面光源の前に遮る物を置くと影が出て、on/off で画像差がある (シナリオで判定)。
