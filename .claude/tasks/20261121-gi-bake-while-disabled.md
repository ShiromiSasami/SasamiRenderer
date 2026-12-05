---
title: GI 無効のまま GI ベイクを要求すると Baking のまま進まない
status: verify
agent: any
model: 
auto: false
priority: 3
created: 2026-11-21
updated: 2026-12-05
source: 2026-11-21 自動実行 (20260901-todo120 の破棄確認中に発見)
---

## 判断してほしいこと

### GI 無効のときにベイクを要求されたらどうしますか
- [ ] 要求を断り、ベイクの状態とログに「GI が無効」と出す
- [x] GI が無効でもベイクだけは行う (後で GI に切り替えたときに使える)
- [ ] 今は進めない

## 背景

間接光の経路を SSR / SWRT / HWRT / none にすると GI プローブは無効になる (`Renderer.h:555-577`、行番号は要再確認。クラス名は現在 RenderEngine)。
この状態で `render.gibake start` (`RequestGIBake`, `RendererGI.cpp:166-182`、行番号は要再確認) を送ると、
`StepGIBake` は毎フレーム BVH を更新して `IrradianceProbeGrid::UpdateProbes` を呼ぶが、
UpdateProbes は `!m_enabled` で dispatch せずに true を返す (`IrradianceProbeGrid.cpp:706-718`、行番号は要再確認) ため、
`IsBaked()` にならず状態が Baking のまま残ると読める (コードを読んだだけで、実行しては確かめていない)。

## 回答 (2026-12-05 12:18、Work Hub から)

- GI 無効のときにベイクを要求されたらどうしますか: GI が無効でもベイクだけは行う (後で GI に切り替えたときに使える)

## 自動実行メモ (2026-12-05 18:00)

Work Hub の自動実行 (セッション 574ff89c0258、完了) が終わりましたが、status が doing のままだったので waiting に戻しました。結果は Work Hub の https://hirasawa-yugo.tail7ee032.ts.net:10005/#/s/574ff89c0258 で確かめてください。

## 実装 (2026-12-05)

回答どおり、GI が無効でも明示的なベイクは最後まで進めるようにした。

- `IrradianceProbeGrid::UpdateProbes` (`Source/Renderer/GI/IrradianceProbeGrid.cpp:835-837`) の早期 return を `!m_enabled` から `!m_enabled && !m_explicitBakeActive` に変えた。`m_explicitBakeActive` は `render.gibake start` / `RequestBake` で立ち、ベイクが終わるか取り消されると `StepBake` の最後で落ちる (`GlobalIlluminationSystem.cpp:285,307,762`)。SWRTExecutor の暗黙の更新は今までどおり GI 無効では走らない。
- CB の giEnabled は `m_enabled && m_pso && m_everBaked` のまま (`IrradianceProbeGrid.cpp:704`) なので、GI 無効の間はベイク結果が照明に出ない。`render.indirect gi` に切り替えると `SetEnabled` が CB を書き直し、再ベイクなしで使われる。
- continuous モードを GI 無効のまま on にすると、GI 無効でもプローブ更新が毎フレーム続く (明示的な要求なので止めていない)。
- ノート `Docs/Notes/gi-and-indirect.md` の 6 行目付近に追記した。
- 修正を外してビルドすると、シナリオは `NG bake finishes with GI off (... probes=0/33631 ... phase=Render tail: dispatching GI probes)` で落ちることを確かめた (不具合の再現)。

## 動作確認

1. `python .claude/scenarios/gi-bake-while-disabled.py --build` (PBRApp Release、ビルド込み約 1〜2 分)。期待: 最後が `PASS`、終了コード 0。GI を ssr にしてベイクが baked=1 probes=N/N まで進み、GI は off のまま、`render.indirect gi` 後も baked=1・N/N・phase completed のまま (再ベイクなし) で、IndirectIrradiance ビューの平均輝度が GI off (スカイアンビエントの代替、作業時 148.6) から GI on (プローブ、作業時 82.2) へ変わることを判定する。保存設定の continuous_mode は先に off にする。
2. `python .claude/scenarios/gi-bake-while-disabled.py --build --config Debug --bake-timeout 300`。期待: `PASS`。デバッグレイヤーの id は判定しないので、`Build/bin/x64/Debug/PBRApp.exe.log` を `sev=[01] ` で Grep し、既知 (id=527 など AGENTS.md の一覧) 以外が無いことを見る。
3. 既存の GI ベイク経路が変わっていないことを `python .claude/scenarios/gi-bake-punctual-lights.py` で確かめる (期待: `PASS`)。
