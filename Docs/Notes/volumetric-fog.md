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
