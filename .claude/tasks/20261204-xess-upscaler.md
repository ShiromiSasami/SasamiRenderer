---
title: "XeSS をテンポラルアップスケーラのバックエンドに足す"
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-04
updated: 2026-12-04
source: "20260823-todo199 の分割 (DLSS / FSR / XeSS の 3 つを入れる回答のうち XeSS)"
---
## やること
- `Source/Renderer/Passes/PostProcess/TemporalUpscaler.h` の `ITemporalUpscalerBackend` に XeSS の実装を足す
  (FSR の `FsrTemporalUpscaler.cpp` と同じ形。SDK が無いときは `__has_include` でスタブにする)。
- Intel XeSS SDK (github.com/intel/xess) のヘッダと `libxess.dll` を、FSR の `fetch-fidelityfx.ps1` と同じく取得スクリプトで
  `Libraries/` (gitignore) に置き、ビルド後に exe の横へ写す。ライセンスで再配布できる範囲を先に確かめる。
- `TemporalUpscalerKind` に `Xess` を足し、`render.upscaler` に `xess` を足す。
- 入力の約束 (MV の向きとスケール、ジッタの符号、深度反転) を SDK の資料で確かめて、FSR との違いをノート
  `Docs/Notes/temporal-upscaling-prereqs.md` に書く。

## 完了条件
- `render.upscale 0.5 1 1` と `render.upscaler xess` で active=1 status=ready xess になり、画像がスケール 1 に近づく。
- `.claude/scenarios/temporal-upscaler-fsr.py` を種類を引数で選べるようにして、xess でも PASS する。
