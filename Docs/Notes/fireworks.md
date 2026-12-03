# 花火 (代表ライトによる GI と星のスプライト)

花火 1 発の発光を数本の代表ポイントライトにまとめ、GI プローブと直接光に効かせる。1 粒ごとの光は加算合成のスプライトで描く。
目的は「花火の光が周りの建物にどう回り込むか」を見ること (タスク 20260829-todo145)。既存の ParticleSystem (GPU エミッタ) とは別系統にしてある (ユーザー指定)。

## 構成

- `Source/Renderer/Particles/FireworkSystem.{h,cpp}`: CPU のシミュレーションと代表ライトへの集約。ApplicationCore が持つ (`app.Fireworks()`)。
- `Source/Renderer/Passes/Particles/FireworkSpriteRenderPass.{h,cpp}` と `Shaders/Particles/FireworkSprite_{VS,PS}.hlsl`: 星を SceneColor に加算で描く。タグは `FireworkSprites` で、Particles の後 (無ければ Skybox、Lighting の後) に入る。深度テストは reverse-Z の GreaterEqual で、深度は書かない。頂点リングは CPU 書き込み (gpuCopy=false) を使う。
- `ApplicationCore::TickFireworks` (ApplicationObjectManagement.cpp) が毎フレーム Update と頂点の詰め直しを行う。`SyncLightObjectsToRenderer` がシーンの点光源の末尾に代表ライトを足すので、`light.point` の番号は変わらない。花火が無いときは何もしない。

## 物理と集約

- シェルは抵抗なしの放物運動で上がり、初速 sqrt(2gh) で頂点 (v0/g 秒後) で破裂する。破裂の時刻までは厳密に積分するので、頂点の高さはフレームレートに依らない。
- 星は Fibonacci 球で全方向に飛ぶ。シェルごとに PCG ハッシュで回転させるので、同じ発射番号なら同じ結果になる。線形抵抗 exp(-drag·dt) と重力を受け、明るさは (1 - age/life)^2 で減る。この減り方は目で決めた。
- 集約は Lightcuts (Walter et al. 2005) の「光源の塊を合計強度を持つ代表 1 本に置き換える」考え方に従う。シェルごとに、明るさで重み付けした k-means (Lloyd 法 4 反復、前フレームの中心から warm start) で星を `lightsPerShell` 個に分ける。
  - 分ける空間は星の行き先 (位置 + 速度 × 0.3 秒)。破裂直後は全部の星が同じ位置にいるので、位置だけで分けると最初の数フレームは 1 本に潰れる。
  - ライトの位置はメンバーの現在位置の明るさ重み付き平均。強度はメンバーの明るさの合計 × shellIntensity / starCount なので、破裂直後の合計が shellIntensity になり、星と一緒に減る。range は lightRange にメンバーの広がり (重み付き標準偏差) を足したもの。
  - 上昇中のシェルは明るさ 0.15 の星 1 個とライト 1 本として扱う。

## コマンド

- `fireworks [status]`: シェル数、星数、ライト数、ライト強度の合計、設定。
- `fireworks launch x y z [height=15] [color=r,g,b]`: 1 発上げる。
- `fireworks auto <interval|off> [at=x,y,z spread=5 height=15]`: interval 秒ごとに、範囲内のランダムな位置から色相ランダムで上げる。
- `fireworks set [stars= speed= life= drag= gravity= lights= intensity= range= size= gain= maxstars=]`: 値は全部確かめてから反映する。gain=0 で星を見えなくでき、intensity=0 で光を消せる (描画と光を別々に切れる)。
- `fireworks lights`: 代表ライトの一覧。`fireworks clear`、`fireworks selftest` (CPU の集約の検査 10 項目)。
- `render.gibake continuous on|off`: プローブを一巡ごとに EMA で更新し続ける。動く光を GI に反映するにはこれが要る。continuous では一巡が終わるとすぐ次が始まるので、`baked=` と `probes=` は N/N で止まらない。on のまま閉じると次の起動でも on だった (保存先は未確認)。

## 確認

- `python -I .claude/scenarios/fireworks-gi-lights.py [--build] [--config Debug] [--keep <dir>]` (PBRApp Release で約 2 分 30 秒、2026-12-04)。
- 2026-12-04 の値 (Sponza 回廊、-6,0,0 から height=1.5): FinalLit の平均輝度は星だけ (intensity=0) で 24.9 → 58.5。IndirectIrradiance ビュー (gain=0) は 88.3 → 183.3 で、止めて約 40 秒後に 117.9 まで戻る。EMA なので元の値まで戻るには時間がかかる。

## 既知の制限

- 代表ライトはふつうの点光源なので、直接光にも入り、ポイント / スポット影のスロット (重要度で選ぶ) を取り合う。影を落とすかどうかの区別は作っていない。
- IrradianceProbeGrid のライトバッファはリングになっていない (タスク 20261204-gi-probe-light-buffer-ring)。花火のライトは毎フレーム動くので、この問題に当たりやすい。
- auto で同時に何発も上がると、ライトは 4 本 × シェル数になる。GI プローブに渡る点光源は先頭 256 本だけ (IrradianceProbeGrid.cpp の転送) で、花火のライトはシーンのライトの後ろに付くので、シーンのライトが多いと花火の分から落ちる。直接光側の上限で超えた分がどう扱われるかは確かめていない。
- 入力の上限: auto の間隔は 0 (止める) か 0.05 秒以上、打ち上げの高さは 1000 m まで、上昇に使う重力は 0.1〜100 m/s² に丸める。上昇中の重力は発射時の値を使うので、飛行中に gravity を変えても破裂の高さは変わらない。
- 描画は DX12 でだけ確かめた。DX11 / Vulkan / OpenGL の確認と、Debug ビルドのデバッグレイヤーの確認は済んでいない。
- 星は GBuffer デバッグビューの上にも描かれる。GI の見え方を数値で比べるときは `fireworks set gain=0` にする。
