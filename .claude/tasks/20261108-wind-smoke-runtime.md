---
title: スモークと風のランタイム連携 (S2)
status: done
agent: claude
model: claude-opus-5-5
auto: false
priority: 1
created: 2026-11-08
updated: 2026-12-05
source: ターミナル 2026-11-08 (元の案 A を S1 の後へ)
---

- 窓の切り替えでエフェクトを止めず、粒子を新しい窓へ引き継ぐ (旧 3c)。窓の外は一様風 + タップ風源。
- GPU ステップ (gpu=1) にもタップ風源を渡す。
- ボリューム描画のスモークを通常シーンでも既定にする。

## 20261107-todo041 から統合 (2026-12-05)
W-5 の後半「GPU 粒子ステッパーにも風源を渡す」。
- `20261119-wind-gpu-particles.md` は done で、「実行時風源は GPU ステップに入らない」と記録されている。ここで残りを扱う。

## 進捗 (2026-12-05)
- 窓の切り替えで粒子を引き継ぐ処理 (旧 3c の `AdoptSwappedField`) は 2026-11-19 に済んでいた。残っていた「窓の外は一様風 + タップ風源」を足した。
  `WindParticleStepParams` に keepOutside / outsideWind / sourcesInside / sourceCount / sources[8] を足し、CPU (`StepWindParticle`) と
  GPU (`WindParticleStep_CS.hlsl`) の両方で、keepOutside のとき窓の外の粒子を消さずに一様風 + 風源で動かす。ストリーム窓 (`IsStreamWindow()`) のときだけ有効。
- GPU ステップ (gpu=1) に風源を渡す。グリッドの中は CPU では `DynamicWindAugmentedField` が足すので、GPU だけ sourcesInside=1 で足す。
  StepParams は 416 B、params リングのスロットは 256 B 境界に丸めて 512 B。status に keepOutside= sources= を出す。
- ボリューム描画を既定 on にした (`WindEffectsSplatRenderer::m_volume = true`)。ボリュームパスが無い (DX12 以外) フレームはスプライトに戻る。
- ボリュームが既定 on になったため、`voxel.wind.fx surface 1|mesh` と Iso-surface のチェックで等値面を選んだときはボリュームを off にする (`WindEffectsSplatRenderer::SetSurface(app, on)`)。
  前は volume が on のままだと等値面が出なかった。
- `fluid.wind add` の座標・速度・r= で nan / inf を ERR にした (窓の外の粒子に風源を足すようになり、NaN が SDF の添字へ流れるのを防ぐ)。
- `voxel.wind.fx selftest` に check 9 (窓の外の粒子が外の風 + 風源で動き続ける) を足した。
- やっていないこと: 火の煙・炎・火の粉は今までどおり窓の端で消える。窓の外の SDF 距離は端の値で代用するので、外での衝突は粗い。GPU 経路は DX12 のみ。
  gpucheck は風源を渡さない (CPU と GPU の一致確認用のため)。GPU で風源と窓の外の風が効いていることは、粒子の状態で比べていない
  (シナリオが見るのは CPU が詰めた値と生存数だけ。続きは `20261205-wind-gpucheck-outside-sources.md`)。
  風向を変えた直後、再投影が終わるまでは窓の中が古い風、窓の外が新しい風になる (投影の待ち時間の間だけ)。

## 動作確認
- `python -I .claude/scenarios/wind-smoke-runtime.py --build --launch` が終了コード 0 (PASS) で終わること。
  selftest の outsideVel=、ボリュームが既定で volume=1、`fluid.wind add` の後に GPU の煙ストリームが keepOutside=1 sources=1、clear で sources=0、
  nan / inf の風源が ERR、surface 1 でボリュームが off になること、[Exit] 行を確かめる。
  Debug でも `--config Debug` で同じく通ること。
- 目で見ること (FluidApp、Bistro、`voxel.wind.overlay on mode=project`、`voxel.wind.fx smoke on`):
  - カメラを動かして窓が切り替わっても、煙が途切れずに流れ続け、窓の外へ出た煙が一様風の向きに流れること。
  - `voxel.wind.fx gpu 1` のまま、画面をタップ (または `fluid.wind add`) すると、煙が風源の向きに押されること。
  - 何も設定せずに煙がボリューム表示 (スプライトの丸でなく、もやの見た目) になること。

## 動作確認の結果
2026-12-05、HEAD 6855baa で確認した。
- `python -u -I .claude/scenarios/wind-smoke-runtime.py --build --launch` は終了コード 0 (PASS) で、約 20 秒かかった。
  全 20 項目が OK だった。selftest に outsideVel= が出た。ボリューム命令なしで volume=1 になった。`fluid.wind add` の後、gpu=1 の煙ストリームが keepOutside=1 sources=1 readAlive>0 になり、gpuErr は出なかった。
  clear の後は sources=0 になった。nan の速度と r=inf の半径はどちらも ERR になった。surface 1 ではボリュームが off になった。WM_CLOSE で閉じ、[Exit] 行も出た。
- 同じシナリオを `--config Debug` で流すと、ビルド込み約 112 秒で終了コード 0 (PASS) になり、同じ 20 項目が OK だった。
  Debug の `FluidApp.exe.log` に sev=0/1 の行は無かった。sev=2 は既知の id=1328/745/821 だけだった (シナリオは判定しないので Grep で確かめた)。
- ユーザーに確かめてほしいこと (目で見る項目で、シナリオでは判定できない)
  - FluidApp で Bistro を開き、`voxel.wind.overlay on mode=project` と `voxel.wind.fx smoke on` を入れる。カメラを動かして窓が切り替わっても、煙が途切れずに流れ続け、窓の外では一様風の向きに流れるか。
  - `voxel.wind.fx gpu 1` のまま画面をタップする (または `fluid.wind add` を入れる) と、煙が風源の向きに押されるか。GPU 粒子の動きを数値で比べる確認は `20261205-wind-gpucheck-outside-sources.md` に残っている。
  - 何も設定しなくても、煙がもやのようなボリューム表示になるか。
