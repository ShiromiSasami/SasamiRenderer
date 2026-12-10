---
title: "1,000 行を超えたレンダラー周りのファイルを分ける (提案)"
status: done
agent: any
model: 
auto: false
priority: 4
created: 2026-12-03
updated: 2026-12-09
source: "20260823-todo198 の作業中に見つけた (AGENTS.md: ~1000 行を超えたら分ける)"
---
20260907-todo098 (done) の後続。

## 済み
- (なし。下の 4 件は未着手)

## 残り
行数は 2026-12-03 時点の値。1000 行超の一覧は着手時に `wc -l` で作り直す。
- `RendererRenderTargets.cpp` は存在しない。新規作成する分割先で、分割元は `Source/Renderer/Runtime/Renderer.cpp:762` の ApplyRenderSize 付近 (行番号は要再確認)。
- `Source/Application/Debug/RemoteControl/DebugRenderCommands.cpp` は 2,362 行 (2026-12-05 実測)。下の 1 件目と同じ対象で、分割の候補。

## 対象 (2026-12-03 時点の行数)
- `Source/Application/Debug/RemoteControl/DebugRenderCommands.cpp` 約 2,200 行 (2026-12-05 実測 2,362 行): `render.*` のコマンドを領域ごと (影、GI・間接光、ポストプロセス、デバッグビュー、アップスケール) の Register 関数に分け、ファイルを分ける。中身の移動だけで済む。
- `Source/Renderer/Resources/RenderPipelineStateCache.cpp` 約 1,130 行: シェーダー一覧 (shaderSpecs) と PSO 作成を、ポストプロセス用 (createPostPso の呼び出し) とそれ以外に分ける。移動だけで済む。
- `Source/Renderer/Runtime/Renderer.h` 約 1,520 行: 既に RendererXxx.cpp に分けた機能ごとの状態 (テンポラルアップスケール、反射プローブなど) を小さな構造体にまとめて別ヘッダへ移す。メンバーの参照が変わるので移動だけでは済まず、約 60 ファイルが再コンパイルになる。
- `Source/Renderer/Runtime/Renderer.cpp` 約 1,170 行: ApplyRenderSize とターゲット作成を RendererRenderTargets.cpp へ移す。移動だけで済む。

## 判断してほしいこと
### どのファイルから分けますか (複数可)
- [x] DebugRenderCommands.cpp
- [x] RenderPipelineStateCache.cpp
- [x] Renderer.cpp
- [x] Renderer.h
### 進め方
- [x] 選んだものを移動だけで分ける (挙動は変えない)
- [ ] 今は進めない (他の大きな未コミット作業が落ち着いてから)

## 回答 (2026-12-04 00:11、Work Hub から)

- どのファイルから分けますか (複数可): DebugRenderCommands.cpp、RenderPipelineStateCache.cpp、Renderer.cpp、Renderer.h
- 進め方: 選んだものを移動だけで分ける (挙動は変えない)

## 統合
2026-12-09 に `20261209-merge-split-large-files.md` の段 1 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
