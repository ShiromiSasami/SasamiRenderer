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
- 未実装: 深度ミップチェーンからの読み (H4b)、bent normal の出力と利用 (H4c)、薄い遮蔽物の補正。いまは深度をミップ 0 だけで読む。
- 確認: `.claude/scenarios/runtime-ao-gtao.py [--build] --config <構成,...>` (method 切り替え、GTAO / off / SSAO の画像差、
  exe.log)。2026-12-06 に PBRApp Release (DX12) で PASS。DX11 / Vulkan / OpenGL は実行時未確認で、速度は測っていない。
