# ボリュメトリックフォグ

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- Volumetric fog VF-1a (2026-11-03, idle-task, PBRApp Release run, CinemaApp Debug debug layer: no sev 0/1 messages, all five
  configs built): `VolumetricFogRenderPass` (Passes/Lighting, always inserted after "Skybox" else "ProceduralSky" else
  "Lighting", declares nothing while disabled; default off) draws `VolumetricFog_PS` full screen over SceneColor with blend
  ONE / SRC_ALPHA (PS returns in-scatter S and transmittance T). Per pixel: 48-step march (IGN start jitter) of an exponential
  height fog, Hillaire 2015 step integration, HG phase, sun lit through ONE comparison tap of the cascade SelectShadowCascade
  would pick (no PCF; VSM mode and untrusted SWRT count as lit), constant ambient. Own root signature
  (RenderPipelineStateCacheVolumetricFog.cpp: 16 root constants b0, t0 depth, t1 shadow array, b1 LightCB, s1 shadow cmp).
  `render.fog on|off|status [density= falloff= base= albedo= g= dist= steps= sun= ambient=r,g,b shadows=0|1]`. Sponza 1264x681:
  0.28 ms. VF-1b (2026-11-03, idle-task, same checks): `render.fog froxel` (default) first draws `VolumetricFogInject_PS`
  as a full-screen triangle over a 160x90 viewport (one pixel per froxel column, SceneColor bound with writes masked) that
  walks 64 exponential slices (edge k = 1 m * (dist / 1 m)^(k/64), Wronski 2014) and writes the running (S, T) into
  `FroxelFogVolume` (Source/Renderer/Fog, RGBA16F 3D UAV, created on the first froxel enable, rests in UNORDERED_ACCESS); the
  apply PS samples it once (texel k = integral to edge k+1). A pixel pass, not CS, because the render graph transitions the
  shadow map to PIXEL_SHADER_RESOURCE only. Root signature: 20 constants (g_fogExtra.x = scene time), t2 SRV, u1 UAV, s0
  trilinear clamp. `noise=0..1` = 2-octave value noise medium (look values). Sponza: march 0.36 ms, froxel 0.07 ms (noise 0.10).
  VF-1c (2026-11-06, PBRApp Release run, Debug built): `render.fog temporal=0|1 blend=` (default 1, 0.05). The inject PS
  jitters each froxel's sample depth per frame (golden-ratio frame offset + per-column IGN), reprojects the froxel centre
  with the previous frame's PV into the other of two RGBA16F 160x90x64 history volumes (`FroxelFogVolume` ping-pong, t3
  read / u2 write) and blends new = lerp(history, sample, blend) (Hillaire 2015 / Wronski 2014). The history is dropped
  while the fog is off or temporal=0. 44 root constants (prev PV 20-35, prev camera 36-39 w = blend, 40 jitter, 41 history
  valid). Sponza density 0.1: the vertical column streaks of temporal=0 are gone (Build/keep/vf1c_temporal_off/_on.png),
  a faint dither remains; VolumetricFog scope 0.067-0.079 ms either way (within noise). Not done: history rejection on
  disocclusion / fast camera moves (a 5% blend should trail for ~20 frames; not measured). DX12-only.
  VF-2 (2026-11-07, PBRApp Release run, Debug debug layer: no new messages, only the pre-existing id=527/1328/745/820/821):
  point and spot lights scatter in the fog. `FogPunctualInScatter` (VolumetricFog_Common.hlsli) loops over the frame's
  LightSystem point/spot buffers (root SRVs 8/9 = t4/t5, counts u_lightCounts.xy) with the surface path's falloff
  (PunctualLightFalloff, u_debugParams.z) and cone smoothstep, times the HG phase, scaled by `render.fog local=S`
  (g_fogExtra.y, default 1, 0 = off; also 0 when the buffers are missing). Used by both froxel inject and march.
  UNSHADOWED (the spot/point shadow maps are not bound), no light clustering (every light, every sample). Sponza + one editor
  spot + one point, density 0.08 local=3: glow around them (Build/keep/vf2_local_off.png / _on.png, GBuffer view was
  IndirectIrradiance in those shots); VolumetricFog scope 0.083-0.093 ms off vs 0.099-0.103 ms on (froxel).
- VF-1c-2 / VF-2b / VF-2c (2026-12-10, PBRApp Release run; Debug not built, no debug-layer run): scenario
  `.claude/scenarios/volumetric-fog-reject-local-shadows.py --build --launch` (Sponza corridor, auto exposure off, one
  shadowed point light + one spot light, density 0.08 local=3; images in `Build/tmp/volumetric_fog_reject/`).
  - VF-1c-2 `render.fog reject=0|1` (default 1, constant 42): the inject PS clamps the reprojected history to the min / max
    of this frame's samples in slices k-1, k, k+1 of the same column (Karis 2014 neighbourhood clamp, along the column
    only: the 2D neighbours are other pixel threads). The k+1 sample is taken one iteration ahead, so the medium is still
    evaluated once per slice. The inject pass reads no depth and evaluates every froxel, so there is no screen-space
    disocclusion; the ghosts are moved lights / casters and camera moves. Point light moved -4,3,0 -> 4,3,0 and shot at
    once vs the converged image (changed>8): reject=1 1.0 %, reject=0 98.9 % (the old glow trails). Cost 0.215 vs
    0.217 ms (within noise).
  - VF-2b `render.fog localshadows=0|1` (default 1, constant 19): the local shadow atlas (ShadowMapManager, the same SRV as
    DeferredLighting's spot / point shadows, outside the render graph) is bound at t8 (root table 13, 14 bindings now).
    One comparison tap per sample (spot: its VP; point: cube face by the major axis), no PCF and no normal offset, the
    temporal jitter smooths it. Only lights holding a shadow slot are shadowed (render.localshadowslots). On vs off
    changed>8 3.2 % (noise floor 0.06 %): the glow under the arches darkens. Cost 0.215 vs 0.154 ms off.
  - VF-2c `render.fog cull=0|1` (default 1, constant 43): each column intersects its view ray with every light's range
    sphere first and keeps up to 32 crossing lights with their slice interval (+-1 slice); each slice evaluates only the
    lights whose interval holds it. More than 32 falls back to every light. Froxel inject only: the march path and the
    apply pass still loop over every light. Cull on vs off changed>8 0.03 % (same image). 2 lights: 0.215 vs 0.196 ms
    (the list costs a little); +24 small point lights (range 3): 0.28-0.31 vs 0.33-0.34 ms (three runs).
  - Limits: DX12 only (debt, as the rest of the fog). No PCF, no 2D history clamp, no velocity-based rejection. The
    clamp can flicker thin features along a column (not seen in the Sponza shots). The column list is per pixel thread
    (no shared froxel grid as in UE / Frostbite), so its cost grows with lights x columns.
  - Not verified: the more-than-32 fallback (the scenario never puts 33 lights on one column); the spot shadow on its own
    (the scenario switches both kinds together and checks the slot of the point light only); the frame count between
    the light move and the shot is not pinned, so the 1 % vs 99 % ghost numbers are one sample each, not a fixed frame.
- FG-2 wind haze (2026-12-10, task 20261207-fluid-v2-wide-haze, PBRApp Release built and run; Debug not built, no
  debug-layer run). Scenario `.claude/scenarios/fog-wind-haze.py [--build] --launch [--keep <dir>]` (dxc -WX of the three
  shaders, Sponza corridor, auto exposure off, about 80 s without the build; images in `Build/tmp/fog_wind_haze/`).
  - Plan from prior art. UE's volumetric fog and Frostbite (Hillaire 2015) keep participating media in a low-resolution
    volume and add every medium's extinction before lighting it; Wronski 2014 does the same per froxel. Animated media in
    those engines are mostly noise volumes scrolled by a wind vector, not simulated. A carried field is Stam 1999's
    semi-Lagrangian step (back-trace by the wind, trilinear sample), which stays stable at any time step. What applies:
    a coarse world-space window, semi-Lagrangian advection, extinction added in the shared medium function. Unknown /
    speculative: the source pattern, height profile and decay are look values, not measured haze.
  - `WindHazeField` (Source/Renderer/Fluid, `WindHaze_CS.hlsl` CS_Advect 4x4x4) keeps res x layers x res cells
    (default 64x16x64, cell 2 m = a 128 m x 32 m window) centred on the camera and snapped to whole cells. Each frame
    (RendererFrameGraph StepFrameTailSimulations, GPU scope "WindHaze") it back-traces every cell by WindAt (ambient
    `smoke.wind`, DynamicWindSources, the projected voxel wind; same kernel as the water fog sheet), samples the previous
    window trilinearly, decays by exp(-dt/tau) and adds source*dt. Source = rate x lerp(1, patches, noise) x
    exp(-max(y-base,0)/height); the 2-octave patches (~12 m / ~4.5 m) drift with the ambient wind. Cells that trace
    outside the previous window and a reset take the steady state source*tau. No pressure projection (the voxel wind is
    already divergence free; the haze carries no velocity).
  - The state is two `StructuredBuffer<float>` (ping-pong) with a 16-float header written by the CS (origin, 1/cell,
    counts, extinction per unit density), so the fog reads it without extra constants. The fog root signature was at 63
    of 64 DWORDs, so the haze SRV is a descriptor table (param 14, t9; a root SRV would cost 2). `g_fogExtra.z` is now a
    bitmask (1 water fog sheet, 2 wind haze; FogWaterSheetOn / FogWindHazeOn). `WindHazeExtinction` is added inside
    FogExtinction, so it reaches the froxel inject and the march alike; it fades out over 8 cells at the xz edge and 2
    cells at the top and bottom of the window.
  - `render.fog haze [on|off] [density= rate= tau= noise= height= base= cell= res= layers=]` (default off, density 0.02,
    rate 0.25, tau 8 s, noise 0.7, height 8 m, base 0, cell 2, res 64, layers 16; res 32-256 and layers 8-128, at
    least four times the edge fade so the fades do not overlap). The reply has haze= active= fog=
    cells= steps= origin= and the settings, plus error= when the pipeline failed. The haze only shows with `render.fog on`.
  - Measured (two runs): density 0.05 on vs off changed>8 85-89 % (froxel) and 85-86 % (march), noise floor 0.5-0.6 %.
    Wind: with noise=1 density=0.15, two shots 6 s apart over rows 0-250 (arches, no fox) give maxAbs 4 without wind
    and 12-15 with a crosswind `smoke.wind 0 0 1 8` (three runs; the scenario needs more than calm + 4). A wind along
    the view (`1 0 0 8`, the camera looks +x) gave only 6-17 over eight runs (3 s and 6 s apart), and a denser haze
    (0.3) made it weaker (the upper rows fog over evenly). changed>8 over the whole image only rises from about 0.5 % to 1.2 %, so the drift is a soft
    gradient. GPU WindHaze about 0.009 ms (one sample).
  - Limits: DX12 only (debt, as the rest of the fog: WindHazeField::CreatePipeline returns an error elsewhere). The fog
    reads the state of the previous frame (one frame lag). Moving the window drops what leaves it and refills the new
    edge with the steady state, so a fast camera sees the source pattern, not carried haze, at the edge. The haze is not
    shadowed separately (it uses the fog's own sun / local lighting). Reallocating (res= / layers=) waits for the GPU;
    a failed allocation drops both buffers and the haze stays inactive (error= in the reply). While the haze is off,
    root table 14 gets the depth SRV as a placeholder (every table must hold a valid handle). The simulation constant
    buffer is one upload buffer rewritten every frame, as in WaterFogSheet; whether a frame still in flight can read
    the next frame's constants depends on the renderer's frame pacing and is not checked (review finding, open).
  - Not verified: Debug build and the D3D12 debug layer; the voxel wind and DynamicWindSources paths (the scenario uses
    only the ambient wind); other apps than PBRApp; how it looks over a large open scene (Sponza is a closed corridor).
    The wind check cannot tell advection from the source pattern, which also drifts with the ambient wind: a broken
    back-trace would still pass it.
