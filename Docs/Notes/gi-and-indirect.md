# GI プローブ・間接光の方式・ライティング項ビュー・スカイアンビエント

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- GI probe bake (SA-3, 2026-11-03, PBRApp Release; Debug run shows only the 3 pre-existing id=527 ReSTIR barrier errors, also seen
  without a bake). An explicit bake (`render.gibake start`, StepGIBake) sets `IrradianceProbeGrid::SetExplicitBakeActive`, which keeps
  SWRTExecutor's implicit `UpdateProbes` out; before, both advanced the same round-robin index, so every other 512-probe batch was
  written by the SWRT call (proven with `render.gi backface classify`). The same flag lets the explicit bake run while GI is off
  (`render.indirect ssr|swrt|hwrt|none`); before 2026-12-05 it stayed in Baking at 0/N. The CB's giEnabled still follows the GI
  switch, so the probes only light the scene after `render.indirect gi` (`.claude/scenarios/gi-bake-while-disabled.py`). SWRT materials now multiply baseColor by the mean linear
  albedo texture and roughness/metallic by the mean G/B of the glTF metallic-roughness texture (CPU, <=16k texels per image,
  `GpuSoftwareRayTracer`); Sponza's metallicFactor is 1 with metallic ~0 in the texture, so every probe hit was a white metal with
  no diffuse bounce. This also changes SWRT reflections / ReSTIR (not looked at). Multi-bounce (`GI_ProbeBounce.hlsli`, DDGI
  Majercik 2019 sec. 4): a front-face hit adds albedo/pi * the grid's irradiance read from the u0 buffer being written (slight
  run-to-run variation); a one-shot bake runs `render.gi bounce [passes] [gain=]` full passes (default 4, gain 1).
  `render.gi backface reject|twosided|classify` (default reject = DDGI). Sponza corridor (sun 135/45): screen mean 0.05 -> 1.28 of
  255, still dark (no direct sun reaches it); GI off + sky ambient 0.5 reads 18.8 (SA-3c in TODO).
  Probe visibility (2026-11-08, Work Hub "shadow patterns on walls cut at the probe ranges", PBRApp Release run, Debug debug
  layer: only the pre-existing id=527/1328/745/820/821). The patterns came from the GI probes, not the reflection probes:
  `GI_ProbeVisibilityWeight` compared an L2-SH fit of the hit distance (SH .w) with a smoothstep 0.25 cell wide, and the SH
  iso-lines showed as hard arcs on walls (with visW = 1 they vanished; Build/keep/gi_vis_pattern/). Now DDGI (Majercik 2019,
  RTXGI DDGIProbeBlendingCS / DDGIGetVolumeIrradiance): each probe has an 8x8 octahedral map of (E[d], E[d^2], accumulated
  weight) stored AFTER all probes' SH in the same buffer (`IrradianceProbeGrid::kElementsPerProbe` = 9 + 64 float4, same
  t10/u0 bindings; `GI_ProbeVisibility.hlsli`, no border texels: bilinear taps wrap across the octahedral edges by hand).
  GI_ProbeUpdate_CS traces 4 extra distance-only rays per thread (256 per probe, Fibonacci, back faces x0.2, clamped to
  1.5 x |spacing|), thread i blends them into texel i with cos^50 weights; moments fold in by accumulated weight, reset on the
  first pass of a new bake (`UpdateDesc::resetVisibility`, or a never-baked buffer), continuous mode floors the blend at the EMA
  alpha. Lighting and the bounce use Chebyshev^3 floored at 0.05, wrap weight ((n.l+1)/2)^2+0.2 and the 0.2 weight crush, so
  the sum never reaches 0 (the trilinear fallback is gone). SH .w is written 0. Probe cache v4 (v3 caches are rejected and
  rebaked). Sponza initial view, IndirectIrradiance: the wall arcs are gone (irradiance_chebyshev.png). Not measured: bake GPU
  cost of the extra rays (a 4-pass rebake of 8932 probes finished within ~5 s wall clock), light leaking through thin walls
  compared with the old weight (one view checked only).
  Probe classification (2026-11-09, Work Hub "shadow-like darkening at mesh / building corners", PBRApp Release run):
  probes inside walls or columns (the grid is fixed, no relocation) kept their weight and darkened inside corners. Each bake
  pass now writes the back-face share of the 256 visibility rays (stored negative in groupshared, abs() for the moments) into
  SH coefficient 0 .w, and `GI_ProbeClassWeight` multiplies a probe by 1e-6 when the share exceeds
  `IrradianceProbeGrid::m_backfaceThreshold` (0.25 = RTXGI probeFixedRayBackfaceThreshold; GIProbeGridCB / GIUpdateCB field,
  also in the bounce lookup). `render.gi classify <share>|off` (no rebake needed); the probe debug spheres draw off probes
  magenta. Probe cache v5. Sponza initial view, IndirectIrradiance: the dark bands in both inside corners are gone
  (Build/keep/gi_corner/a_off.png / a_on.png / a_probes.png; changed>8 11%). Not done: probe relocation (RTXGI moves probes out
  of geometry; here they are only switched off, so a region whose 8 probes are all off falls back to their plain mean).
  Roof stripes re-measured (2026-12-05, task 20260902-todo114, PBRApp Release run, Debug not built): Bistro from above
  (camera.setTarget 60 40 -40, setYawPitch 0 0.7, `render.gbuffer IndirectIrradiance`, exposure 0.15) still shows black
  zigzag blocks on the far-left roof with the default grid (2.84 m). Refitting the same 2.84 m grid to
  box=0,-2,-90,120,45,30 only moves its origin and turns the near-left roof into a checker of black blocks, also in FinalLit
  with the sun on; `render.gi classify off` or `backface twosided` removes them (334k px change), so the blocks are probe
  classification switching off every probe around the roof surface (the fallback above). A 1.42 m grid (272k probes,
  37 MB, bake 23 s) does not remove them. `render.gi bias <share>` (default 0.25 = the old hard-coded value; GIProbeGridCB
  probeNormalBias, shading lookup only, the bake's bounce lookup keeps 0.25) A/B: 0.05 leaks dark blotches onto roofs and
  walls, 0.5 makes the roofs even but darkens the street. Images: Build/keep/todo114/. Check:
  `.claude/scenarios/gi-probe-normal-bias.py`. Not done: probe relocation, a per-surface fix for the all-off fallback.
  Probe relocation (2026-12-05, task 20260902-todo114, user decision, PBRApp Release run, Debug not built): RTXGI
  DDGIProbeRelocationCS (Majercik et al. 2021, JCGT 10(2)) as `GI_RelocateProbe` in GI_ProbeUpdate_CS. A new one-shot
  bake first runs `render.gi relocate <passes 0..8>` (default 2, 0 = off) full passes that only move probes (no SH /
  visibility write, `UpdateDesc::relocatePass`); the first puts every probe back on its grid point
  (`resetProbeOffset`, also every bake pass of a bake with relocation 0). Rules as RTXGI: back-face share of the 256
  visibility rays > 0.25 -> move to closest back face + minFrontface/2; closest front face < minFrontface (0.1 x min
  spacing) -> toward the farthest front face when it lies on the other side (step capped at minFrontface, RTXGI 1 unit);
  otherwise back toward the grid point; a move is kept only inside the 0.45 x spacing ellipsoid. The offset is SH
  coefficient 1..3 .w (`GI_ProbeOffset`); GI_SampleProbeGrid and GI_ProbeBounce use it for the direction and the
  Chebyshev test, the trilinear weight stays on the grid point (RTXGI DDGIGetVolumeIrradiance). Probe cache v9.
  Deviation: a probe whose rays miss (nothing within 1.5 x cell diagonal) for more than 10 % never moves through a back
  face. Without it the near-left Bistro roof turned fully black: the classify view (`render.gi backface classify`) shows
  the probes under that roof see only front faces (a closed, unlit attic) while those above it see sky plus back faces,
  so the roof is single-sided or faces inward, and RTXGI's rule pushed the above-roof probes into the attic
  (Build/keep/todo114/reloc_a_classify.png, reloc_b_classify_noguard.png). This also corrects the guess above: the black
  blocks come from above-roof probes classified off by that roof, not from probes inside walls; relocation does not
  remove them (the guard leaves those probes where they are). The bake reads `render.gi relocate` once per request, and
  relocation passes do not advance the bake frame index, so the bake passes trace the same rays with relocation on or
  off. Measured on the shifted grid (IndirectIrradiance, exposure 0.15): relocate 2 vs 0 changes 91k px (changed>8
  1.2 %, maxAbs 182), mean luma 95.74 -> 95.46; the frame looks the same and the near-left roof checker is unchanged
  (Build/keep/todo114/reloc_a_off.png, reloc_b_on.png). A rebake with relocate 0 matches the first (1477 px, maxAbs 12).
  A first measurement that let relocation advance the jitter showed 390k px and +2.4 luma: that was ray noise.
  With the classify-open-sky fix below (2026-12-06), relocate 2 darkens the frame (123.03 -> 121.57): the right
  building's window recesses, balconies and dormers lose light leaked from probes inside the walls (up to -7 mean luma
  per 1/12 of the frame), the near-left roof is unchanged. Against a 1.42 m grid bake (relocate 0, 128.6k probes,
  5 min), relocate 2 is closer on the pixels it changes by more than 8 (23.5k px: mean abs error 30.7 -> 23.6, mean
  bias +23.2 -> +5.7), so the darkening is a fix. The scenario checks the near-left roof region instead of the frame
  (with the guard removed: roof 160.1 -> 90.4).
  Check: `.claude/scenarios/gi-probe-relocation.py`.
  Limits: the probe debug spheres stay on the grid points (DebugProbeGrid_VS cannot read the offset; t10 is pixel-shader
  only); a probe deeper than 0.45 x spacing inside geometry cannot leave its cell; continuous refreshes keep the offsets of the first bake and do not relocate again; during a rebake over a finished
  bake (and after cancelling one mid-relocation) shading reads the new offsets with the old SH / moments; the
  10 % miss share is a guess tuned on one view. Not measured: bake time of the two extra passes, Debug / debug layer.
  Classification keeps open-space probes (2026-12-05, task 20261205-gi-classify-open-sky, PBRApp Release run, Debug not
  built): the bake writes back-face share 0 (SH coefficient 0 .w) for a probe whose visibility rays miss for more than
  kRelocMaxMissShare (10 %), the same open-space test as the relocation guard, so `GI_ProbeClassWeight` keeps it. Probe cache v10. Shifted
  grid, Bistro roofs (exposure 0.15): classify on vs off was 368k px with mean luma 101.85 / 125.80 (near-left roof
  checker), now 17.9k px with 125.95 / 125.63 and no black blocks (Build/keep/gi-classify-open-sky/bistro_*.png). Sponza
  corridor (camera -9 2 0, exposure 1): the classify-on frames before and after differ by 7161 px (changed>8 0.41 %) with
  no dark band; classification barely changes this view either way. Not checked: the 2026-11-09 inside-corner view
  (Build/keep/gi_corner/), other scenes. Check: `.claude/scenarios/gi-probe-classify-open-sky.py`.

- Indirect lighting method (2026-11-12, task 20260903-todo113, user decision: a literal four-way choice, GI default,
  PBRApp Release run, Debug built): GI probes / SSR / SWRT reflection / HWRT (DXR whole pipeline) are mutually
  exclusive (`RendererEnums::IndirectLightingMethod`, `Renderer::Get/SetIndirectLightingMethod`, `render.indirect
  gi|ssr|swrt|hwrt|none`, PBRApp Rendering "Indirect Lighting" combo; the old separate specular/diffuse selectors are
  gone). The probes give indirect DIFFUSE only, so a reflection method leaves diffuse to IBL / sky ambient. SetGIEnabled(true)
  clears both reflections and enabling a reflection turns GI off, so `render.gi on`, `render.ssr 1`, `render.swrtreflection 1`
  and the settings loader keep the rule: PBRApp.settings.ini with SWRT reflection 1 and the GI default now boots in GI.
  SetRenderPathMode alone does not touch GI (the DXR path reads neither), so render.path 1 reads back as hwrt.
- SWRT reflection texture state (2026-12-09, task 20261202-swrt-reflection-barrier-527, code change only, not run yet): the
  texture rests in ALL_SHADER_RESOURCE (created as `RhiResourceState::ShaderResource`, 0xC0); its barriers in
  `SWRTExecutor::ExecuteReflections` assumed PIXEL_SHADER_RESOURCE and hit Debug id=527 sev=1 on the first SWRT frame.
  Check: `.claude/scenarios/gi-bake-swrt-surfacecache.py --config Debug` (no longer excludes that id).

- Lighting term views (GI-V1, 2026-11-05, Discord "I can't see the second bounce", PBRApp Release run): GBufferDebugView 17..21
  (`render.gbuffer IndirectDiffuse|IndirectSpecular|DirectLighting|IndirectIrradiance|IndirectTotal`, PBRApp GBuffer Debug combo)
  run DeferredLighting_PS itself (not GBufferDebug_PS) and return one term: indirect diffuse (GI probes / IBL / sky ambient),
  indirect specular (probe / sky IBL after the coverage fade; the SSR / SWRT composites also run for 18 and 21, like FinalLit),
  direct (sun + punctual), incoming indirect E/pi before albedo / AO, and diffuse + specular. Sponza courtyard (sun 135/45, rebaked):
  the probes carry sky blue and warm stone bounce into the arcade (Build/keep/gi_v1_indirect_irradiance.png); short-range colour
  bleeding (curtain onto floor) does not show at the probe spacing; SWRT reflection radiance read ~0.1/255 there (IBL 0; cause not
  checked). Views are tone mapped like the final image, so their means do not add up exactly (exposure; not checked).

- Sky ambient (SA-1, 2026-11-02, Discord, CinemaApp Release A/B + Debug debug layer 0 errors): with GI probes off and IBL
  intensity 0, Deferred/CookTorrance indirect diffuse is kd * EvaluateDiffuseIrradianceFromSh(N)/pi * albedo * ao *
  `skyAmbientIntensity` (RenderSettings, default 0.5; LightCB u_debugParams.w). u_diffuseSh is the environment's SH, else a
  sky/ground hemisphere projected on SH in UpdateFrameLighting (c0 = Y00 2pi(S+G), c1 = 0.488603 pi(S-G); colours by eye).
  `render.skyambient [i] [sky= ground=]`, PBRApp Rendering > AO "Sky Ambient". Baked GI probes win the branch, so PBRApp
  (probe cache loaded) shows no change; the probes already contain the sky miss term. The IBL branch now needs intensity > 0.
  SA-2 / SA-3c (2026-11-18, task 20261102-todo228, PBRApp Release run, Debug built): in the same case (GI off, IBL 0) the
  environment specular is `EvaluateSkyAmbientSpecular` (PBR_IBL.hlsli: the same SH along R / pi x EnvBrdfApprox (Karis 2014)
  x specular occlusion x skyAmbientIntensity; a roughness ~1 blur, L2 SH holds no sharp lobe), also in CookTorranceGGX_PS;
  `render.skyambient spec=0|1` (default 1, LightCB lightCounts[3] bit 4). Sponza overview, GI off: metal hangers / lamps that
  were black now read, mean luma 90 -> 112 (the stone gets a pale sheen too). GI probe miss rays see the procedural sky x
  `giSkyRadianceScale` (default 4, `render.gi sky=S`, next bake; CB field skyRadianceScale = the old visibilityPad; the
  hit-side flat ambient stays at intensity 1). Probe cache v6. 2026-12-04 (task 20260825-todo185): the hit-side flat
  ambient, hard-coded 0.1 grey until then, is the sky ambient's hemisphere average (sky + ground) / 2 x skyAmbientIntensity
  (`LightSystem::GetSkyAmbientFlatColor`; defaults give (0.105, 0.128, 0.163)), for GI probes and for SWRT reflection /
  ReSTIR hits alike; `render.skyambient` takes effect on the next bake. Probe cache v7. Check:
  `.claude/scenarios/gi-bake-sky-ambient.py` (PBRApp Release, default view: mean luma 5.07, skyambient 0 + rebake 0.96, so
  this flat term carries most of the indirect light there). Not run: Debug, SWRT reflection A/B, other apps. Mean luma at sky 1/4/8/16: courtyard overview
  27/43/59/81 (no clipping), the corridor only 11.4/12.4/13.7/15.7: few probe rays there escape to the sky, so this does not
  light it (Build/tmp/todo228/c_*.png). Not run: Debug with the debug layer, CinemaApp / other apps.
  SA-4 sky visibility from the GI probes (2026-12-09, task 20261204-sky-ambient-visibility, PBRApp Release built and run,
  Debug NOT built): GI_ProbeUpdate_CS projects "radiance ray missed" (64 rays, g_maxTraceDistance) onto L1 SH per probe,
  stored in SH coefficient 4..7 .w and blended with the irradiance EMA (probe cache v11). With GI off, Deferred /
  CookTorrance read it through the same 8-corner weights as the irradiance (`GI_SampleProbeSkyVisibility`, cosine
  convolution / pi, open sky = 1) and multiply the sky ambient diffuse (along the bent N) by it and the sky specular and coat
  by it along R. `render.skyambient vis=0|1` (default 1, LightCB lightCounts[3] bit 1024); 1 everywhere when nothing is
  baked (GI CB probeDataValid) or no probe covers the pixel. Check: `.claude/scenarios/sky-ambient-probe-visibility.py`.
  Results (images in Build/keep/sky_ambient_vis/): todo180 leaf IndirectSpecular sRGB (31.9, 29.1, 22.5) -> (1.1, 0.9, 0.6),
  leaf FinalLit (37, 60, 25) -> (2, 3.5, 0.9); above the roofs IndirectIrradiance mean 130.6 -> 112.5; Sponza nave
  (camera -9,2.5,0) metal FinalLit 55.2 -> 2.7, whole frame 58.8 -> 4.1. GI off has no bounce light, so the arcades and the
  lower courtyard, which see almost no sky, go nearly black: the metal hangers are black again (open; UE's sky light answers
  this with Min Occlusion / Occlusion Tint, awaiting a decision in the task). Limits: needs a finished bake (DX12 only, the
  probe GI is DX12-only debt); L1 is low frequency, so the specular term is a rough directional estimate; 64 rays per probe
  give noise; pixels outside the masked probe set get no occlusion.
  SA-4b floor (2026-12-10, same task, user answer "add a floor like UE Min Occlusion"; DXC compile of both shaders only,
  C++ NOT built, NOT run): the visibility becomes lerp(min, 1, vis) in Deferred / CookTorrance, min from
  `render.skyambient min=0..1` (default 0.3, RenderSettings::skyAmbientProbeVisibilityMin, LightCB runtimeAoParams.y).
  The scenario now also compares the nave metal for min=0 and min=0.3 (min=0.3 must be brighter and keep >= 25 % of
  vis=0). Measured 2026-12-10 (PBRApp Release built and run, scenario PASS twice; Debug NOT built): nave metal FinalLit
  vis0 55.2 / vis1 min0 2.7 / vis1 min0.3 22.4, whole frame 58.9 / 4.1 / 24.2; leaf IndirectSpecular (31.9, 29.1, 22.5)
  -> (9.9, 8.9, 6.6), leaf FinalLit (37.4, 60.3, 25.1) -> (12.8, 23.4, 7.7); above the roofs IndirectIrradiance 130.6 ->
  121.9. With min=0.3 the hangers and lamps stay visible (darker than vis=0); images Build/tmp/skyvis/.
  Auto exposure (2026-11-25, same task, user answer "match it with exposure or auto exposure"; PBRApp Release run, Debug
  NOT built): `render.exposure auto [on|off|status] [key= comp= min= max= speed=]` (default off; also the camera
  Details' Exposure section). `AutoExposure` (Passes/PostProcess, runs inside ToneMapSceneColor, not a graph pass):
  AutoExposureMeter_PS writes sum(log L) + count of 8x8 samples per tile into a 16x16 R32G32 target, copied to a
  4-slot readback read after that slot's BeginFrame fence wait (4 frames old, no extra wait). exposure = clamp(key x
  2^comp / exp(mean log L), min, max) (Reinhard 2002), approached by 1 - exp(-dt speed) (UE exponential, dt <= 0.1 s);
  the first read jumps to the target. `AutoExposureSettings` defaults key 0.18 / comp 0 / min 0.05 / max 64 / speed 1.5.
  Sponza corridor (0,3,3 yaw 1.2, sun 40/57, max 1024): manual 3.5 -> 73, mean sRGB luma 12.8 -> 137 (courtyard
  clips); comp=1 doubles the target. Scenario `.claude/scenarios/20261102-todo228.py`. DX12 only; split views share
  one meter (adapts once per recorded view). The 64 default max caps this corridor at 64.
  PBRApp default on (2026-12-06, task 20261022-todo055, user decision): `PbrAppRenderDefaults()` in
  Sample/PBRApp/RenderingAppSettingsFile.cpp sets `autoExposure = true` (RenderSettings{} stays off for the other apps),
  and PBRApp.settings.ini stores `autoExposure` and `autoExposureKey / CompensationEv / Min / Max / Speed` sparsely
  against that default; an invalid set falls back to the defaults. golden.ps1 turns it off for the captures and back
  on afterwards; scenarios that fix `render.exposure <f>` send `render.exposure auto off` first. Check:
  `.claude/scenarios/pbrapp-auto-exposure-default.py`. Arcade pose of todo055 (target -0.19,0.46,1.69 yaw 1.72 pitch
  0.235) with GI probes: avgLum 0.0016, target ~110, so the 64 max clamps it (mean sRGB 106 there).
- Punctual lights in the GI probe bake (2026-12-04, task 20260825-todo188, PBRApp Release run): probe-ray hits evaluate
  every point / spot light (`ShadePBRAtHit` in GI_ProbeTracing.hlsli, `TraceAnyHit` shadow ray, same falloff as SWRT
  reflection; buffers t6 / t7 filled by `IrradianceProbeGrid::FillLightDataBuffer`, up to kMaxPointLights / kMaxSpotLights).
  Both bake callers pass the lights: `GlobalIlluminationSystem::StepBake` and, since this task, the SWRT first auto-bake in
  `SWRTExecutor.cpp` (it used to pass none). Sponza corridor (camera -9,2,0 yaw 1.5708), point light -6,1.2,0 range 20
  intensity 40: `render.gbuffer IndirectIrradiance` mean luma 83.2 -> 139.4 after the rebake, back to 83.2 when cleared.
  Scenario `.claude/scenarios/gi-bake-punctual-lights.py`. Not run: Debug, the SWRT auto-bake path itself (only built),
  spot lights. Not checked: whether the probe cache hash covers the lights (cache vs bake settings: task
  20261204-gi-probe-cache-bake-settings). Not fixed: the light buffer is one
  upload buffer rewritten every UpdateProbes call (the CB is ringed), task 20261204-gi-probe-light-buffer-ring.
- ReSTIR GI (2026-12-04, task 20260802-todo201, built only, not run): `render.restirgi [0|1] [temporal=0|1]
  [spatial=0..8]` (default off, temporal 1, spatial 4). Ouyang et al. 2021 on SWRT: `SWRT_ReSTIR_GI_CS.hlsl`
  `CS_ReSTIRGI_Temporal` traces one cosine ray per pixel from the GBuffer point, shades the hit (emissive +
  albedo * sky ambient * occlusion + sun with a shadow ray; a miss is the flat sky ambient at 1000 m), merges the
  reprojected history (prev VP; reject on normal dot < 0.9 or |x1 - x1_prev| > 0.1 * camera distance; M cap 20);
  `CS_ReSTIRGI_Spatial` merges N neighbours within 30 px with the Jacobian (rejected outside 0.1..10) and casts one
  visibility ray to the chosen sample. Output RGBA16F (rgb = E/pi, a = M) is DeferredLighting t24 (LightCB
  lightCounts[3] bit 32), used in place of the probe / IBL / sky ambient diffuse and multiplied by the material AO only.
  Runs inside `SwrtReSTIRLightingRenderPass` after ReSTIR DI (no new pass). Reservoirs: 2 x 48 B per pixel
  (`GpuSoftwareRayTracer::m_restirGIReservoir`). Separate switch, not a `render.indirect` mode, so it can be A/B'd
  against the probes without touching their exclusivity. Scenario `.claude/scenarios/restir-gi.py`.
  Known gaps: hits ignore point / spot lights and the probe bounce (one bounce only); biased 1/M combine (no 1/Z
  MIS); no CPU reference selftest; no motion vectors, so moving objects lose history only through the normal /
  depth test; history keeps its stored Lo, so a light / sky change fades out over up to M=20 frames instead of
  at once; a reused sky sample's visibility ray stops at 99.9 % of 1000 m; target pdf is luminance(Lo) * cos at the receiver; full resolution 1 spp cost not measured; DX12 only
  (SWRT is DX12 only, debt).
- NRD on the SWRT ReSTIR reflection (2026-12-07, task 20261107-restir-nrd-enable, PBRApp Debug + Release, RTX 4070 Ti
  driver 32.0.16.1742): `render.swrtnrd <0|1>` (default 0; reply `swrtNrd= active= initFailed=`) replaces the old
  `constexpr kEnableReSTIRNrdDenoiser = false`. The NRD integration (RELAX_SPECULAR, NRD 4.17.3 / NRI 178) is created
  on the first ReSTIR frame after it is turned on; a failed `RecreateD3D12` logs `[SWRT NRD] RecreateD3D12 failed
  result=N, using the raw shaded result` and sets initFailed, and 0 or a failure keeps the raw shaded result. NRI now
  gets the engine's graphics queue (with no queue family its DeviceWaitIdle waited on nothing) and NRD's frameIndex is
  its own counter from 0 (`m_nrdFrameIndex`), since the Debug integration asserts it is +1 per frame. Turning it on
  again restarts the NRD history, and the switch is part of the SWRT reflection cache's lighting hash so a cached
  reflection is not reused across a toggle.
  The abort the old comment describes did not reproduce: Debug with the debug layer and Release both run, and so does
  Debug with the old setup (no queue, `m_restirFrameIndex`). GPU-based validation and other drivers were not tried.
  On the start view NRD on vs off differs by ~1100 px against ~200 px of noise, not visible by eye (brick wall,
  little reflection). Scenario `.claude/scenarios/swrt-restir-nrd.py`. Open: a view where the denoise shows, the M5 inputs
  (motion vectors, matrices) by image, task 20261207-swrt-nrd-inputs-view.
- IBL policy (2026-11-01, user): IBL is basically NOT used (`render.ibl` stays 0). Do not "fix" dark shading by turning IBL on;
  fix the light setup instead. PBRApp.scene had the sun at pitch 89 deg (straight down), which left every wall at NdotL ~ 0 and
  black without IBL; it is now yaw 135 / pitch 45 deg (Build/keep/pbr_scene_sun45_noibl.png). PBRApp.scene is CRLF.
- Sparse probe layout (2026-12-05, task 20260903-todo111): `render.gisparse [0|1]` (default 1; `render.giprobes`
  reports `probes` = stored, `gridProbes` = virtual grid). Prior art: Unity Adaptive Probe Volumes (probes only in
  bricks near geometry, reached through an indirection), UE Volumetric Lightmap (brick indirection texture), DDGI
  probe classification (Majercik et al. 2021: off probes are skipped but stay allocated, so no memory is saved).
  Design: one level, the virtual grid (origin / spacing / counts, trilinear lookup) unchanged; only grid points
  within one spacing of a ray-tracing scene triangle (world AABB grown by max(1, `render.gi bias`) spacings, clamped like
  GI_SampleProbeGrid) are stored, so a shaded point on or near geometry has all 8 corners and matches the dense grid.
  Buffer in float4 elements: `[0,P*9)` SH, `[P*9,P*73)` visibility, `ceil(V/4)` grid -> probe map (float, -1 = not
  stored), `ceil(P/4)` probe -> grid map; floats are exact below `kMaxGridProbes` = 2^24. Shaders:
  `GI_GridProbeIndex` (GI_Common.hlsli) skips missing corners in GI_SampleProbeGrid and GI_ProbeBounce,
  GI_ProbeUpdate_CS takes each probe's grid position from the probe -> grid map, DebugProbeGrid_PS discards missing
  points (V instances are still drawn). The mask is built only at the grid fits and the toggle
  (`GlobalIlluminationSystem::ReallocProbeLayout`), log `[GI] probe mask: kept P of V grid probes (ms)`. Cache .bin
  v8; ImportProbeData rejects a cache whose map tail differs from the current mask.
  PBRApp default grid (2026-12-05, Release): 33631 of 98532 kept, 37.97 MB vs 110.51 MB dense, mask build 295 ms.
  IndirectIrradiance mean luma (exposure 0.15) roof 121.39 vs 120.82, start view 4.98 vs 5.08. Per-pixel
  differences were large (roof 419k px, changed>8 16.5 %) because the bake jittered rays by dispatch frame and a
  probe is dispatched on another frame in each layout; with that frame term set to 0 the layouts differed by 747 px
  against 7699 px between two dense bakes. Since 2026-12-06 the jitter seed is `m_bakeJitterPass` (bake passes
  finished, relocation passes excluded), so both layouts trace the same rays; after that change (2026-12-06 Release)
  mean luma roof 120.53 vs 120.53, start view 6.78 vs 6.79, changedPx roof 5274 (dense rebake 2429), start 1805 (5703). The start view keeps moving by 1000-1450 px in
  every layout (curtain hem, by eye), so the scenario allows 3000 px there. Probe spheres from above the roofs: the regular lattice in the sky is gone,
  spheres near buildings stay. Scenario `.claude/scenarios/gi-probe-sparse.py`.
  Limits: anything not in the RT scene (dynamic or non-RT objects) inside an unmarked cell gets no probe GI (zero,
  no fallback); geometry added after a fit, or a `render.gi bias` raised above 1 after it, needs a refit or
  `render.gisparse 1` again; grids over 2^24 points are rejected (no per-point arrays are built); V is still capped by the probe budget (using
  the saving for a finer spacing is task 20260902-todo114); no multi-level octree; probe GI is DX12 only (debt).
  Fixed 2026-12-06: DEVICE_HUNG (0x887A0006) as soon as the sparse probe spheres were drawn in Release (every run
  of `render.gi probes 1` on a sparse layout, even with radius 0.01; never on the dense layout, never in one Debug
  run). The loads after `discard` in DebugProbeGrid_PS still ran for discarded points (DXIL's discard does not
  branch; an early `return` instead of `discard` did not hang), at probe index `(uint)-1`, ~4 G elements past the
  t10 root SRV (no bounds check); NVIDIA reported the fault as a hang. The PS now clamps the index; callers that skip with `continue` (GI_SampleProbeGrid,
  GI_ProbeBounce) were not affected. Task 20261205-gi-sparse-device-hung.
