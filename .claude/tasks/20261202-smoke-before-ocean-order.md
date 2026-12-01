---
title: 煙・パーティクルのパスが海 (OceanSurface 系) より前に入る
status: todo
agent: any
model: 
auto: false
priority: 3
created: 2026-12-02
updated: 2026-12-02
source: 2026-12-02 自動実行 (20261201-pass-sequence-rebuild-followups の確認中に発見)
---

`EnsureSmokeVolumePassInserted` / `EnsureParticlePassInserted` / `EnsureParticleVolumePassInserted` は "FluidSurface" の直後に入る
(`Source/Renderer/Runtime/RendererPassSequence.cpp:457, 472, 506`)。海の系統 (OceanSurface、FoamThickness、FoamSprites、
UnderwaterBackdropCopy、Underwater) も "FluidSurface" の直後に入るので、CinemaApp の一覧は
`FluidSurface,Particles,SmokeVolume,ParticleVolume,OceanSurface,...,Underwater` になる (起動直後も組み直し後も同じ)。
煙のコメント (同 454-456) は「水の後に置いて、水の上の煙を重ねる」なので、海に対しては意図と逆に読める。

今は海と煙を両方出すアプリが無いので、見た目には出ていない (未確認: 実際に重ねたときの見え方)。

## 判断してほしいこと

### 煙・パーティクルを海より後に置きますか
- [ ] 海の系統の後 (Underwater の前か後かは実装時に画像で比べる) に置く
- [ ] 海と煙を同時に使うアプリができるまで今のままにする
- [ ] 今は進めない

## メモ

- 確かめるコマンド: `python -I .claude/scenarios/render-pass-rebuild-order-backends.py CinemaApp --skip-backends --skip-debug` (手順 1 の一覧を表示する)。
