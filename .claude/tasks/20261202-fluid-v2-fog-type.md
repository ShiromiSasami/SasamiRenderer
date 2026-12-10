---
title: 流体 V2 — 流体種別「霧・靄」を追加する (地面を這う霧 → 広域の靄)
status: done
agent: any
model: 
auto: false
priority: 2
created: 2026-12-02
updated: 2026-12-07
source: 20260729-todo204.md (流体 V2 残り) から分割。2026-11-08 の回答で「霧・靄から作る」。親 20260729-todo204 は完了済み
---

## 背景
水以外の流体種別は霧・靄から作る。回答 (2026-12-02 23:37): 両方 (地面を這う霧を先に作る)。

今あるもの (2026-12-02 にコードで確認)。
- 水面に沿う霧: `WaterFogSheet` (`20261109-water-fog-sheet.md`、done)。2D の密度と速度を風で流し、VolumetricFog の媒質に足す。水面が無いアプリでは動かない。
- 空間全体の一様な霧とハイトフォグ: VolumetricFog (`Docs/Notes/volumetric-fog.md`)。流体として動くわけではない。
- 3D の煙: `SmokeVolumeSim` (`Source/Renderer/Fluid/SmokeVolumeSim.h:42`)。温度モード (`smoke.buoyancymode 1`) の力は
  `-densityWeight * rho + beta * (T - Tamb)` (`Shaders/Compute/Fluid/SmokeVolume_CS.hlsl:320`)。
  `smoke.temperature 0 <alpha> 0 <cooling>` と `smoke.look speed=0` で「自重で沈んで床を這う霧」は今のコマンドの組み合わせで出せるはず (未確認)。
  描画は煙の raymarch (`SmokeVolume_PS.hlsl`) で VolumetricFog とは別。

## 残り
1. 地面を這う重い霧 (ドライアイス・谷霧): SmokeVolumeSim の温度モードを土台に、プリセットと霧向けの見た目 (薄く白い散乱) を足す。まず上の組み合わせで出るかを確かめる。
2. 広い範囲をゆっくり流れる靄: VolumetricFog の密度を風で運ぶ低解像度の 3D 場を新しく作る。シーン全体に効くが新規実装が大きい。1 の後。

## 完了条件
- 1: FluidApp で床を這う霧が出るプリセットがあり、on/off の画像差分で確認できる。
- 2: VolumetricFog に風で流れる 3D 密度場が入り、`render.fog` から on/off できる。
  → 2026-12-07 に `20261207-fluid-v2-wide-haze.md` へ分割した。このタスクは 1 だけで閉じる。

## 実装メモ (2026-12-07)
- プリセット: `ApplyGroundFogPreset` (`Source/Application/Debug/SmokeLookControls.cpp`)。温度モードで beta 0・放出温度 0
  (力は `-alpha * rho` だけ)、上向き速度 0、放出位置を箱の xz 中心・床から 2 セル上、dissipation 0.05、箱 8 m / 64 セル、fog look 1。
  箱の大きさが同じでも煙は毎回クリアする (`SmokeVolumeSim::ClearField`)。
  `smoke.look fog` と Smoke タブの "Ground fog preset" ボタンから呼ぶ。`smoke.look reset` は浮力モード・温度係数・vorticity・fog look と、
  放出位置の高さ (床から 0.2 m) も既定に戻すようにした。
- 見た目: `SmokeVolumeSim::SetRenderFogLook` (0..1) をカメラ CB の extra0.w で SmokeVolume_PS に渡し、albedo と ambient を白い霧の値へ寄せる。0 なら従来と同じ。
- 確認用: `smoke.look profile` (密度の読み戻し、`mass` / `meanY` / `low`)。
- 背景にある「今のコマンドの組み合わせで出るはず」は、実機では確かめていない。プリセットの数値もまだ実機で調整していない。
- 着手時、別の作業の書きかけ (ShaderBlobCache の移動) のため build-app.ps1 は C1083 で失敗した。その後移動が済み、
  変更した 4 つの .cpp は MSBuild の ClCompile (Release) で個別にエラー・警告なしで通った。SmokeVolume_PS.hlsl は dxc -WX で通った。
  リンク (アプリ全体のビルド) と実行はまだ。
- 詳細は `Docs/Notes/smoke.md` の「地面を這う霧のプリセット」。

## 動作確認

1. `python -I .claude/scenarios/smoke-ground-fog.py --build --launch` (Release)、続けて `--build --config Debug`。
   期待: 終了コード 0、末尾に PASS。シナリオは次を判定する。
   - `smoke.look fog` の応答が fog=1 buoyancyMode=1 beta=0 speed=0 size=8、放出位置が床から 0.5 m 以内。
   - 8 秒後の `smoke.look profile` が mass>0、meanY<0.2、low>=0.6 (床に溜まっている)。
   - smoke 0 の画像と霧の画像の差 (imgdiff の changedPx) が max(5000, ノイズ床の 3 倍) を超える (on/off の画像差分)。
   - 同じ密度場のまま `smoke.look fog=0` にした画像より、fog look 1 の画像の平均輝度が 0.5 以上高い (見た目の切り替え)。
   - `smoke.look reset` で fog=0 buoyancyMode=0 speed=2 size=4、放出位置が床から 0.2 m に戻り、6 秒後の既定の煙の meanY が霧より 0.1 以上高い。
   しきい値は実機で測っていない。NG が数値のしきい値だけなら、出力の `-- fog profile:` / `-- smoke profile:` / `changedPx` の値を本文に書き、
   画像を見て霧が床を這っていればしきい値をシナリオ側で直してよい。
2. 目視: `Build/tmp/smoke_ground_fog/fog_on.png` で、白い霧が箱の床 (8 m 四方) に沿って低く広がっていること。
   `smoke_on.png` (既定の煙) は灰色で上に昇る柱になっていること。霧が箱の外に出ないのは仕様 (箱の壁)。
3. 目視 (UI、任意): FluidApp の Smoke タブに "Ground fog preset" ボタンと "Fog look" スライダーがあり、押すと霧に、
   "Reset size / density" で煙に戻ること。

## 動作確認の結果
2026-12-07 に確認した。完了条件 1 を満たすので done にした (2 は `20261207-fluid-v2-wide-haze.md` に分割済み)。

1. `python -I .claude/scenarios/smoke-ground-fog.py --build --launch` は終了コード 0、PASS (ビルド込み 64 秒)。
   - `smoke.look fog` → fog=1 buoyancyMode=1 beta=0 speed=0 size=8、放出位置は床から 0.5 m 以内。
   - fog profile: mass=22279.3 meanY=0.0115 low=1。smoke profile (reset 後 6 秒): mass=1450.7 meanY=0.489 low=0.292。
   - ノイズ床 changedPx=0、霧の on/off は changedPx=36415 (changed>8 が 6.05%)。
   - 平均輝度は off 197.149 / fog look 1 197.701 / fog look 0 193.128。
   - reset で fog=0 buoyancyMode=0 speed=2 size=4、放出位置 0.2 m に戻った。WM_CLOSE で閉じ、exe.log に [Exit] あり。
2. `python -I .claude/scenarios/smoke-ground-fog.py --build --config Debug` は終了コード 0、PASS (13 秒、ビルドのみ)。
3. 目視 (Release の PNG を `Build/tmp/sgf_rel_imgs/` に控えた)。`fog_on.png` は白い霧が床の中央に低く広がり、
   `smoke_on.png` は細い灰色の柱が上に昇っていた。`off_a.png` は煙なし。霧は箱の床全体ではなく中央の放出位置まわり
   (床の奥半分ほど) に溜まっている。

ユーザーに確かめてほしいこと
- FluidApp の Smoke タブに "Ground fog preset" ボタンと "Fog look" スライダーがあり、押すと霧に、"Reset size / density" で煙に戻ること (UI 操作は自動では確かめていない)。
- 霧の広がり (8 秒で床の中央付近まで) と白さが、ドライアイス・谷霧として十分か。プリセットの数値は実機で調整していない。
- Debug は起動しておらず、デバッグレイヤーの id は見ていない (手順はビルドだけ)。
