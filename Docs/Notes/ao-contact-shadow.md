# コンタクトシャドウ・RTAO・SSAO

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- Contact shadow denoise (2026-11-03, Discord "black dots between the caster and its shadow", CinemaApp Release run,
  Debug run with the debug layer: 0 errors, all five configs built). The directional contact shadow (12-step march with
  spatial IGN jitter, `PBR_ContactShadow.hlsli`, split out of PBR_Shadow.hlsli) is a binary hit/miss per pixel, which left
  isolated black dots. `ContactShadowRenderPass` (Mask, BlurH, BlurV, inserted before "Lighting") writes it to an R8 mask
  (`ContactShadowMask_PS`) and blurs it with a separable cross-bilateral filter (`ContactShadowBlur_PS`: 9 taps, sigma 2 px;
  tangent-plane distance relative to camera distance x0.02 + pow(N0.N,16); Tomasi & Manduchi 1998 / SVGF-style edge stops).
  DeferredLighting_PS reads it at t21 (root 22) while LightCB u_lightCounts.z = 1 (`LightSystem::SetContactShadowMaskActive`,
  set each frame in EnsureAndImportFrameTargets). `render.contactshadow [blur 0|1]` (default 1; 0 = old inline march).
  CinemaApp character shot: isolated dark dots (>25 below the 3x3 median) 98 (blur 0) -> 18 (blur 1) = 18 with contact
  shadows off; Build/keep/contactshadow_blur_ab.png. Not blurred: punctual-light contact shadows (still inline per light),
  the GBufferDebug shadow view and the forward CookTorrance path. GPU cost not measured. No temporal accumulation.
  Native DX11 (CS-2a, 2026-11-03, Release_DX11 run): `Dx11ContactShadowGenerator` runs the same mask + blur from the
  shared bodies (`ContactShadowMaskBody.hlsli` / `ContactShadowBlurBody.hlsli`, included by Native/ContactShadow/*_PS with
  their own CB, FXC ps_5_0) on the depth/normal prepass, now shared with SSAO and run once (`RenderNativeDepthNormalPrepass`);
  NativeMesh_PS multiplies shadowTerm by t5 when u_exposureParams.y = 1 (opaque draws only). The bodies test depth only
  (the DX11 prepass writes normal.w = 1). Checked with the D3D11 debug layer (2026-11-03): `SASAMI_DX11_DEBUG_LAYER=1` / run-wsl.ps1 `-Dx11DebugLayer` turns it on in Release_DX11 and logs ID3D11InfoQueue messages ([D3D11] id= sev=) each frame; PBRApp Sponza blur 0/1 -> 0 messages after the sky draw got its own viewport (id=384 on the first frame).
  The native Vulkan/GL frames still have NO contact shadows (forward PCF only): CS-2b/2c in TODO.
- RTAO (SWRT AO) flicker (2026-11-04, user "PBR flickers when the camera moves", PBRApp Release run, Debug debug layer: no new
  messages, DX11/Vulkan/GL built). Cause: the SWRT AO ran as a Scene-phase completion node, i.e. AFTER Lighting, so every frame
  was lit with the previous frame's AO. `SwrtAmbientOcclusionRenderPass` (service `executeSoftwareAmbientOcclusion`) now runs
  it right before "Lighting". `SwrtAoDenoiser` (SWRT_AO_Temporal_CS: SVGF-style bilinear reprojection, taps rejected by
  depth/normal, history length in .y, alpha 1/len >= 1/16; SWRT_AO_Blur_CS: 2 edge-aware a-trous iterations, Dammertz 2010)
  filters it in place; `render.runtimeao.denoise [0|1] [history= blur= depth= normal= plane= showlen=]` (default on). With
  denoise the AO frameIndex advances every frame (before, it only moved with GI probe updates, so rays were fixed). Measured
  with a motion-compensated residual (pitch sweep 6 px/frame, residual / mean luma): 4.94% before, 3.23% after = RTAO off;
  the rest is texture/geometry aliasing (no TAA, P1). Denoiser GPU cost not isolated (AO total 2.7-4.4 ms, noisy).
  Since 2026-12-08 (todo083 phase 3) its root signature and two PSOs are created through IRhiDevice
  (CreateRhiPipelineLayout / CreateRhiComputePipeline, borrowed from the device); heap, barriers and dispatch are still
  D3D12. Check: `.claude/scenarios/pso-rhi-swrt-ao-denoise.py [--build] [--config Debug]` (denoise 0 / 1 / showlen image diffs).
  The SWRT AO texture rests in ALL_SHADER_RESOURCE (created as `RhiResourceState::ShaderResource`); its barriers in
  `SWRTExecutor.cpp` assumed PIXEL_SHADER_RESOURCE and hit Debug id=527 sev=1 on the first dispatch until 2026-12-08.
- SSAO stability (2026-10-30, Discord, PBRApp Release run, Debug built, DX12-only): `SsaoStabilitySettings` (noise white|tiled4x4|IGN,
  blur NDC 5x5|linear 5x5|linear 4x4 box, minRadiusPixels, temporal reprojection `SSAOTemporalRenderPass` with distance reject + 3x3 clamp)
  via `render.ssao [...] | old | stable` and PBR Controls > SSAO Quality. All zero = old SSAO (assumed from code, not checked bit for bit).
  The temporal pass declares its targets only while `SetActive(true)` (set in EnsureAndImportFrameTargets after the import); declaring
  an un-imported target failed the whole graph (grey screen). PBRApp saves it to settings.ini `[ssao_stability]` (2026-11-22,
  sparse like the rest, defaults = SsaoStabilitySettings{}; read back through SetSsaoStability; NOT built (MSBuild would not start that day), NOT run). CAUTION: PBRApp.settings.ini has
  `runtimeAoMethod = 1`, so PBRApp runs the SWRT RTAO, not SSAO, and these options do nothing there; use
  `render.runtimeao.method 0` before measuring SSAO. AO view, Bistro from 45 m, yaw sweep: >=3 reversals RTAO 11.8%, SSAO old 0.41%,
  stable 0.22%; only temporal mattered (noise/blur/minpx alone within +-0.2%).

## SSAO シェーダの生成 (.sir、2026-12-05)

- `SSAO_PS.hlsl` と `SSAO_Blur_PS.hlsl` は手で編集しない。元は `Shaders/Effects/AmbientOcclusion/SSAO/SSAO.sir` と
  `SSAO_Blur.sir` で、`python -I Source/NativeTools/Compile/ShaderGen/ssao_shadergen.py <file.sir>` が HLSL (DX12 / DX11 /
  Vulkan) と OpenGL の GLSL 330 (`Source/Renderer/Backends/OpenGL/Generated/*.glsl.inl`、OpenGLShaderSources.cpp が include)
  を同時に書き出す。書ける構文は SSAO_Blur.sir の先頭にある。HLSL の綴りで書き、型名や関数名の置き換えと `MulVM` だけを訳す
  (式は解析しない)。
- コードは D3D の向き (UV 左上原点、pixel = SV_Position.xy) で 1 回だけ書く。GL では生成した main() が v_uv と gl_FragCoord を
  反転して渡し、`Sample_*` が反転して読む。この反転のため、GL では `u_screenSize` を SSAO 本体のプログラムにも渡す。
- GL は `u_ssaoStability` と `u_ssaoStability2.x` を設定しない (0 = 元の SSAO)。DX11 / Vulkan も 0 のままで、
  `SsaoStabilitySettings` は DX12 だけ。`u_ssaoStability2.y` (GTAO の切り替え、下の節) だけは 4 バックエンドすべてが設定する。
  `SSAO_Temporal_PS` は生成の対象外 (GL に temporal は無い)。
- 確認: `.claude/scenarios/ssao-shadergen.py` (生成の一致、dxc / fxc -WX、glslangValidator、約 2 秒)。`--build --launch` で
  PBRApp Release_OpenGL の AO on/off の画像差まで見る (2026-12-05: changed>8 が 2.08%、ノイズ床 0.23%)。

## GTAO (Hi-Z トラッカー H4a、2026-12-06)

- `render.runtimeao.method 2` (`RuntimeAmbientOcclusionMethod::GTAO`、PBRApp の Runtime AO Method で GTAO) で、SSAO パスの
  ピクセルシェーダーが `SSAO.sir` の `GtaoVisibility` を通る。切り替えは `u_ssaoStability2.y = 1`。DX12 は Renderer.cpp の
  SSAO CB、DX11 / Vulkan / OpenGL は `runtimeAoGtao` (RhiTypes.h のフレーム記述) から各バックエンドが書く。ブラー・temporal・
  ノイズの設定は SSAO と共通。
- 方式は Jimenez et al. 2016 (GTAO) で、減衰 (半径の外側 61.5% で弱める) と歩幅の分布 (二乗、最初の 1.3 px を飛ばす) は
  XeGTAO (MIT) に合わせた。コードは写していない。ワールド空間で計算し、スライス方向は同じデバイス深度で 1 px ずらした点との差
  (= ビュー空間の (dx, dy, 0))。スライス × 歩数 × 両側 = 12 / 20 / 32 タップ (quality 0 / 1 / 2、SSAO の標本数と同じ)。
- `runtimeAoIntensity` は可視度の指数 (XeGTAO の finalValuePower 相当。既定 2.5)。bias と thickness は使わない。
- 未実装: 薄い遮蔽物の補正。bent normal は下の H4c 節。
- 確認: `.claude/scenarios/runtime-ao-gtao.py [--build] --config <構成,...>` (method と gtaomips の切り替え、GTAO / off /
  SSAO / ミップ無しの画像差、exe.log)。H4a は 2026-12-06 に PBRApp Release (DX12) で PASS。速度は測っていない。

## GTAO の深度ミップ (Hi-Z トラッカー H4b、2026-12-06)

- GTAO の遠いタップは、深度のミップ 1..4 を横に並べた R32F のアトラスから読む。段は XeGTAO と同じ
  `clamp(floor(log2(offsetPx) - 3.3), 0, 4)` で、0 段は元の深度をそのまま読む。各段の画素は SAO (McGuire 2012) の
  回転格子の選び方 (`q*2 + (q.y&1, q.x&1)`) で 1 段上の 1 画素を写す。平均や max ではないので、写した値は実在する深度になる。
  読む側 (`GtaoTapDepth`) も同じ選び方で写し元の画素を求め、その画素の UV で位置を復元する。タップの UV のまま復元すると、
  段 4 では最大 16 px 離れた視線に深度を置くことになり、斜めの平面が自分を遮蔽する。
- アトラスの配置は `RhiTypes.h` の `GetGtaoDepthMipAtlasSize`: 段 k は `max(1, W>>k) x max(1, H>>k)` で、x は前の段の幅の和、
  y は 0。高さは `max(1, H>>1)`。`SSAO_DepthMips.sir` の全画面パス 1 回で全段を書く (段 k は元の深度から直接選ぶ)。
  ミップ毎のビューやサブリソースのバリアが要らないので、4 バックエンドとも普通の 2D テクスチャ 1 枚で済む。
- 切り替えは `u_ssaoStability2.z = 1`。設定は `runtimeAoGtaoDepthMips` (既定 1)、コマンドは `render.runtimeao.gtaomips [0|1]`。
  0 は H4a と同じ全段ミップ 0 の読みで、画像差と速度の比較に使う。アトラスは GTAO かつ 1 のときだけ描く。
- バックエンド: DX12 は `RenderTargetPool::EnsureSSAODepthMips` で要るときに作り、SSAORenderPass が PSR → RT → PSR を自分で
  切り替える (render graph に import していない)。DX11 は Dx11SsaoGenerator、Vulkan は VulkanAmbientOcclusion (SSAO の
  descriptor set の 102 番に常に結ぶので作成時に SHADER_READ_ONLY へ移す)、OpenGL は OpenGLGraphicsDeviceSsao が持つ。
- 未確認: 速度 (ミップ有り無しの GPU 時間) と、DX11 / Vulkan / OpenGL の実行時の画像差。
- 既知の制約: DX11 / Vulkan / OpenGL はアトラスの確保やシェーダー作成を SSAO 全体の初期化に含めるので、そこで失敗すると
  SSAO や `gtaomips 0` の GTAO も止まる (DX12 は `EnsureSSAODepthMips` の失敗時にミップ無しの GTAO に戻る)。
  Vulkan の SSAO 定数バッファはフレーム枠で共有なので、`gtaomips` を切り替えた直後の 1 フレームは、前のアトラスを読む場合がある
  (`u_ssaoStability2.y` などほかの値も同じ作りで、H4b 以前からの性質)。
- 段数と配置は `SSAO.sir`、`SSAO_DepthMips.sir`、`RhiTypes.h` の 3 か所に同じ式で書いてある。変えるときは 3 か所を揃える。

## GTAO の bent normal (Hi-Z トラッカー H4c、2026-12-07)

- 出力: `u_ssaoStability2.w = 1` のとき、GTAO は AO ターゲット (4 バックエンドとも RGBA8) の .r に可視度、.gba にワールド空間の
  bent normal を `* 0.5 + 0.5` で書く。ブラー (`SSAO_Blur.sir`) は 4 チャンネルをそのまま平均する。SSAO の核は (ao, ao, ao, 1)
  を書くので、ブラー後の .r は変わらない。OpenGL だけは AO テクスチャが R8 だったので RGBA8 に変えた。
- bent normal の求め方は Jimenez et al. 2016 (XeGTAO と同じ式) で、スライスごとに可視アーク上の余弦重み付き平均方向 (スライスの
  媒介変数の |sin h| を含む閉形式 t0 / t1) に射影法線の長さを掛けて足し、正規化する。最初の版は水平線角の中点 (h0 + h1) / 2 を使ったが、
  |sin h| が抜けて、遮るものの無い斜面でも bent normal が視線側へ傾いた。DX11 / Vulkan で壁に空の色が斑に乗ったので厳密式に替えた。
- 背景画素は .gba = 0.5 (復号すると長さ 0) を書く。白 (1, 1, 1) のままだと、背景を読む半透明面やブラーの縁で normalize(1, 1, 1) の向きに引かれる。
- 使い方 (`Shaders/Shared/Common/AoBentNormal.hlsli`、GL は `OpenGLShaderSources.cpp` に同じ判定を写した):
  - 間接拡散: DX12 の `DeferredLighting_PS` は GI プローブ / IBL の SH かキューブ / 空の SH を、N の代わりに bent normal で引く。
    GI プローブは SH の評価方向だけを bent normal にし、法線バイアスと可視性の重みは N のまま (`GI_SampleProbeGrid` の 3 引数版)。
    DX11 / Vulkan / OpenGL の native メッシュは環境キューブか半球アンビエントを bent normal で引く。
  - スペキュラ遮蔽 (DX12 だけ): 可視コーン (軸 = bent normal、cos = sqrt(1 - 可視度)) と反射ローブのコーン (Uludag 2014、
    GPU Pro 5 の Phong 換算) の交わりを、Oat & Sander 2007 の smoothstep 近似で求める。既存の Lagarde の式との min を取る。
    native バックエンドは環境スペキュラを持たないので使っていない。
  - 復号した bent normal が面の裏を向くとき (長さ 0.1 未満、または N との内積が 0 以下) は N を使う。
- 切り替えは `runtimeAoGtaoBentNormal` (既定 1)、コマンドは `render.runtimeao.bentnormal [0|1]`。0 は .gba を書かず、照明も N で引く。
  効くのは方式が GTAO のときだけ。DX12 では `LightCB.u_runtimeAoParams.x`、native では AO 有りのフラグを 2 にして渡す
  (DX11 `u_featureFlags.z`、Vulkan `aoParams.x`、GL `u_hasRuntimeAoTexture`)。
- DX12 で SSAO の temporal (`render.ssao ... temporal`) が有効なフレームは使わない。temporal の出力は .r だけを運び、.g には距離が入るため。
- 2026-12-07、中点近似の版を PBRApp の Sponza 回廊で比べた。DX12 は bent normal の有無で changed>8 が 6.0% (ノイズ 0.6%、AO off 14.8%)
  で目立つ破綻は無かったが、DX11 / Vulkan は壁がざらつき空の色が斑に乗った (環境アンビエントの比重が大きいため目立つ)。
  厳密式にしても、ざらつきは残った。スライスの回転が WhiteHash (`SsaoNoiseMode` の既定で、native はこれしか無い) だと、2 本のスライスの
  bent normal が画素ごとに散り、5x5 ブラーで消えないためである。そこで GTAO だけ WhiteHash を 4x4 タイル (Tiled4x4) に読み替えた
  (`GtaoVisibility` の `noiseMode`)。これは bent normal 無しの GTAO の .r にも効くので、H4b までの GTAO と絵が変わる。
- 直した後 (2026-12-07、`Build/tmp/h4c_keep3`)、4 構成とも `runtime-ao-gtao.py` が PASS した。changed>8 の割合は次のとおり。
  | 構成 | ノイズ (2 回撮影) | bent 有無 | AO off |
  |------|------|------|------|
  | Release (DX12) | 0.62% | 0.72% | 5.75% |
  | Release_DX11 | 0.52% | 20.7% | 23.8% |
  | Release_Vulkan | 0.58% | 22.0% | 24.8% |
  | Release_OpenGL | 0.60% | 20.8% | 24.0% |
  native は環境アンビエントの比重が大きく、bent normal の差が画面の広い範囲で閾値を超える。目で見て、ざらつき・帯・色斑は無く、
  凹んだ所の陰影がやや深くなる程度だった。DX12 Debug (デバッグレイヤー) と速度は確かめていない。
- 既知の制約と推測の部分:
  - コーンの式の定数 (0.244、smoothstep の幅) は出典のままで、このレンダラーに合わせていない。
  - Vulkan の AO デバッグ表示 (`SASAMI_VK_AO_DEBUG`) はブラー画像をそのまま写すので、bent normal を使うと色が付く。
  - 透明な描画: DX11 は従来どおり AO を読まない。Vulkan と GL はフレーム単位のフラグなので、透明面も bent normal を読む。これは H4c 以前から AO について同じ作り。

## CORTAO (2026-12-07、タスク 20261116-cortao-new)

- 出典: Daniel Isheden / Fenris Creations の CORTAO (Circular Occluder Ray-Traced AO、https://github.com/theagentd/CORTAO、
  v1.0.3、MIT)。名前に RT が付くが、ハードウェアのレイトレースではなく画面空間の AO で、SSAO の段を置き換える前提の作り。
- 切り替え: `render.runtimeao.method 3` (`RuntimeAmbientOcclusionMethod::CORTAO`、PBRApp の Runtime AO Method で CORTAO)。
  SSAO パスのピクセルシェーダーが `SSAO.sir` の `CortaoVisibility` を通る。切り替えは `u_ssaoStability2.y = 2`。
  深度ミップのアトラス (`gtaomips`)、bent normal の出力 (`bentnormal`)、ブラー、power の扱いは GTAO と共通で、
  native のフレーム記述では `runtimeAoGtao` と `runtimeAoCortao` の両方を立てる (`RendererEnums::IsGtaoOrCortao`)。
  `.sir` から生成するので 4 バックエンドとも同じコード。
- 方式 (参照実装の解析版、ルックアップテーブル無し): 視線に垂直で、半径の球の見かけの大きさを覆う円盤に、黄金角の螺旋で
  標本を置く (リング i は pow(i / N, 1.75) から pow((i + 1) / N, 1.75))。標本の深度から位置を戻し、中心からの距離が半径未満で
  法線側にあるものを円形の遮蔽物にする。角半径は「半径 × sqrt(リングの面積の割合) × 斜面補正 / 距離」。表を向いた遮蔽物は
  中心を 1 半径ぶん面の奥へずらす。法線の周りの固定の 16 本のレイ (余弦分布の黄金角螺旋) をこの円錐と比べ、遮られなかった
  本数 / 16 を可視度、遮られなかったレイの平均を bent normal にする。標本数は quality 0 / 1 / 2 で 8 / 12 / 16 (参照実装の Low /
  Medium / High)。定数は参照実装の既定値 (画面の高さの 0.2 で半径を制限、ミップのバイアス -4、斜面補正の上限 4、裏面の閾値 0.5、
  裏面の強調 0)。
- 参照実装との違い (どれも未検証の置き換え):
  - ビュー空間ではなくワールド空間で計算する。距離と内積だけなので結果は同じはずだが、円盤の大きさは視点からの直線距離で決めた
    (参照実装はビュー Z)。
  - 深度と法線を詰めた R32_UINT のミップ (2x2 から乱択) の代わりに、GTAO の深度ミップのアトラス (回転格子で 1 画素を選ぶ) を使い、
    法線はアトラスの画素の写し元からフル解像度で読む。ミップの段は `round(log2(リング外径の px) - 4)` を 0..4 に丸める。
  - 乱数は参照実装のハッシュではなく、この SSAO パスのノイズ (`SsaoNoiseRotation`、WhiteHash は GTAO と同じく 4x4 タイルに読み替え)
    から、標本の回転・リング内の位置・接空間の回転・螺旋の向きを作る。4 つが 1 つの値から出るので互いに相関する。
  - 参照実装のフィルターパス (5 / 13 タップの疎なブラー) の代わりに SSAO のブラーを使う。時間方向のフィルターは参照実装にも無い。
  - 可視度に `runtimeAoIntensity` の指数を掛ける (GTAO と同じ。参照実装は強さの設定を持たない。素の CORTAO と比べるなら
    `render.runtimeao.intensity 1`)。
- 既知の偏り (未対処): 固定の 16 本のレイは接平面の成分が打ち消し合わないので、全レイが開いていても bent normal は法線から
  約 2.6° 傾く (計算値)。傾く向きは画素ごとの接空間の回転に従うので、ブラーである程度は平均される。色ムラとして見えるかは未確認。
- 確認: `.claude/scenarios/runtime-ao-cortao.py [--build] --config <構成,...> [--keep <dir>]` (method 3 / 4 の応答、CORTAO と
  AO off / GTAO / SSAO の画像差、DX12 では SSAO パスの GPU 時間)。
- 比較の記録 (2026-12-09、PBRApp の既定視点、FinalLit 984x469、changed>8 は CORTAO との差。比較画像は `Build/keep/cortao/<構成>/`)。
  同じ CORTAO を 2 回撮った差 (noise) は動くキツネが占め、DX12 で約 45000 px、Vulkan 9876 px、OpenGL 8795 px。

  | 構成 | AO off | GTAO | SSAO |
  |------|--------|------|------|
  | Release (DX12) | 29.377% | 28.645% | 27.825% |
  | Debug (DX12) | 29.427% | 28.611% | 27.915% |
  | Release_Vulkan | 19.576% | 22.564% | 19.367% |
  | Release_OpenGL | 18.455% | 22.866% | 18.083% |

  Release_DX11 も 3 つの差がノイズを超えて PASS したが、数値は記録していない。
  SSAO パス (名前が SSAO で始まる render.gputime の合計、8 回の中央値) の GPU 時間は、Release で SSAO 2.18 ms / GTAO 1.74 ms /
  CORTAO 1.82 ms、Debug で 2.45 / 1.75 / 1.53 ms。1 回の計測で、揺れの幅は測っていない。
