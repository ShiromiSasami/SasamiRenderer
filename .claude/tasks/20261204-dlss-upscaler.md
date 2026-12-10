---
title: "DLSS (NGX SDK 直結) をテンポラルアップスケーラのバックエンドに足す"
status: done
agent: any
model: 
auto: false
priority: 3
created: 2026-12-04
updated: 2026-12-09
source: "20260823-todo199 の分割 (DLSS は NGX SDK 直結と回答済み)"
---
## やること
- `ITemporalUpscalerBackend` (`Source/Renderer/Passes/PostProcess/TemporalUpscaler.h`) に NGX の DLSS 実装を足す。
  SDK が無いときは `__has_include` でスタブにし、ビルドは通す (FSR の `FsrTemporalUpscaler.cpp` と同じ形)。
- DLSS SDK (github.com/NVIDIA/DLSS) のヘッダ・`nvsdk_ngx_*.lib`・`nvngx_dlss.dll` を取得スクリプトで `Libraries/` (gitignore) に置く。
  ライセンスと、アプリ ID (開発用 ID で動かすか) を先に確かめる。
- `TemporalUpscalerKind` に `Dlss` を足し、`render.upscaler` に `dlss` を足す。RTX 以外の GPU では status=failed で理由を返す。
- 入力の約束 (MV スケール、ジッタの符号、深度反転、露出) を NGX の Programming Guide で確かめ、ノートに書く。
- シナリオを種類引数で選べるようにする項目は `20261204-xess-upscaler.md` にもあるので、先に実装した方を流用する。

## 完了条件
- RTX の GPU で `render.upscale 0.5 1 1` と `render.upscaler dlss` が active=1 status=ready dlss になり、画像がスケール 1 に近づく。
- RTX 以外では status=failed で理由が出て、バイリニア拡大のまま描画が続く。
- `.claude/scenarios/temporal-upscaler-fsr.py` を種類を引数で選べるようにして、dlss でも PASS する (RTX の機械で)。

## 統合
2026-12-09 に `20261209-merge-temporal-upscale-rest.md` の段 1 に本文ごと移した。作業は未着手のまま移したもので、完了ではない。続きはまとめ先で進める。
