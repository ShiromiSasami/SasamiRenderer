# レンズフレアと水彩

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- Lens flare randomness (LF-1, 2026-11-06, Discord, PBRApp Release run): Silicon Studio mode (render.lensflare.mode 1) gains
  per-ghost random aperture rotation, a linear stretch along the ghost's radial axis (Kawase CEDEC 2019 slide 99 "most ghosts need only
  a linear deformation"), a random vignetting cut direction (slides 64/68), a hard ring at the cut edge on a random subset of ghosts,
  stronger with the light near the centre (slide 73) and lateral chromatic aberration as a per-channel scale of the same aperture
  field (slide 81). `LensFlareRandomness` (RenderSettings) -> LensFlareCB extra3/extra4; `render.lensflare.random [off|suggested]
  [rotate= deform= ringdir= ringedge= chroma=]`; (UI: since 2026-11-12 the view camera's Details, `CameraLensDetails`; before, PBRApp "PBR Controls > Lens Flare") tab (also enable / method / intensity / blades /
  "Look at the sun"). All zero keeps the old code path (same op order; not bit-compared against an old binary). Amounts are look
  values; slides 101+ were not readable. In Sponza the flare needs a bright sky behind the sun (4-tap visibility > 0.6): seen from
  camera (0,30,0) with light.dir 135 30 (Build/keep/lensflare_lf1_off.png / _suggested.png / _max.png).
  Pass order: until 2026-11-19 every pass was AddPassAfter("PostProcess"), so the frame ran PostProcess, Fxaa, LensFlare,
  LightShaft, Watercolor. Since task 20261108-postprocess-pass-order each pass is anchored to the one before it
  (`Renderer::ConfigurePostProcessPasses`): PostProcess, LightShaft, LensFlare, Fxaa, Watercolor. Since 2026-11-20 the four are
  re-inserted whenever `HasRenderPass(tag)` is false (a render-node preset switch rebuilds the list without them; before, a
  one-shot static flag kept them out after the first switch); a missing anchor is logged once. Not run after that change.
- Ray-traced lens flare prescription (2026-12-05, task 20260915-todo084; shaders only, dxc -WX compiled, NOT run in an
  app): `render.lensflare.mode 2` (LensFlareRayTraced_VS/PS, Capcom RE:2023) now traces a real lens, the double-Gauss
  50 mm f/2 of Tronnier US 2,673,491 (Smith, Modern Lens Design p.312, scaled to 50 mm; same data as pbrt's
  dgauss.50mm.dat). `kLensSurfaces` is a design table (R, thickness, n_d, semi-aperture); `DeriveLens()` runs a paraxial
  trace per vertex for the focal length (50.36 mm), back focus (sensor at z 68.15 mm) and entrance pupil (r 12.40 mm,
  f/2.03 wide open; the PS diaphragm, a polygon of 0.72 x the stop radius, draws at about f/3 by area with 7
  blades). Sensor = full-frame width (`kSensorHalfWidth` 18 mm, height from the viewport aspect) and the light's field
  angle is tan = -p * half / f, so its direct image lands on its screen position; the sensor image is turned 180
  degrees for display. This replaced kSensorHalfSize 85 / kSensorZ 106 / kMaxFieldAngleRadians 0.35, and also fixes the
  old x mirroring (light right of centre traced as if left). Brightness: kDisplayScale 2.2e5 replaced by Fresnel
  product x pupil-to-sensor Jacobian (mm^2/mm^2, ddx/ddy of entry and sensor mm) x sun image area / open pupil area
  (diaphragm polygon 0.72 of the stop) x kSunOverDisplayWhite 5e4 (sun 1.6e9 cd/m^2 over a white diffuse surface in
  1e5 lx). Coating (2026-12-06): with uncoated Schlick r0 (~6% per surface) PBRApp showed a white blob over 50-64%
  of the frame, because about ten ghosts wider than the frame (0.03-0.2 of white each at pass intensity 2.5 x sun
  2.5) add up. Every air-glass surface now has a quarter-wave MgF2 layer (n 1.38, 550 nm; Hullin et al. 2011), r0
  from the thin-film formula averaged over 450/550/650 nm (0.4-1.2% per surface), Schlick's angular rise kept;
  cemented interfaces stay uncoated. Achromatic, so no coating colour cast. CPU replica
  `.claude/scenarios/lensflare-raytraced-prescription.py` (1 s, numpy, so run without -I) rasterises the summed frame
  like the GPU: white on 0.1% (uncoated: 48-54%), >= 0.02 of white on ~40%; RMS spot 7 um on axis, light at NDC
  (0.5, 0.3) imaged at (0.499, 0.299). On screen (`lensflare-raytraced-launch.py`, both poses, Build/tmp/
  lensflare_todo084_coat*): a glow on the sun and one bright round ghost point-mirrored through the centre, moving
  opposite to the sun; the frame-wide ghosts are too faint to see. No chromatic dispersion.
- Watercolor W1 (2026-11-08, ToonApp Release run, Debug built, DX12-only, off by default): `render.watercolor [0|1] [density=
  edge= edgewidth= gran= bleed= bleedradius= bleeddepth= paper= shade= paperrgb=r,g,b]` (`RenderSettings::watercolor`,
  `WatercolorRenderPass`, Watercolor_PS, last pass of the PostProcess phase so FXAA does not smooth the grain). One fullscreen
  draw on a copy of the SDR back buffer (HDR10 skipped) + scene depth at t11 (root 11 of the shared root signature): depth-aware
  24-tap disc bleed (a tap behind the pixel by more than bleeddepth is rejected, so near colours run over far ones), edge strength
  from colour + relative reverse-Z depth differences on two 8-tap rings, procedural value-noise paper (no paper texture), pigment
  density C^(1 + (density + edge*e) * accumulation) (MNPR / Montesdeoca 2017) with granulation accumulation
  1 + gran * (1-luma) * 5 * (1-(0.2h+0.8)), times the paper colour. Bousseau 2006 / Montesdeoca 2017 are design references
  only; every constant is a look value. ToonApp default view 1264x681: Watercolor 0.11 ms (Build/keep/watercolor_w1_off.png /
  _on.png). The only static sampler wraps, so taps are clamped half a texel inside (else a dark frame). No ToonApp UI (W2), no
  hand tremor / dry brush (W2), no temporal coherence of the paper (screen-fixed). Debug layer not run.
  W2 (2026-11-21, task 20261108-watercolor-w2-toon-hard; ToonApp Release built, shaders compiled offline with dxc, NOT run):
  `render.watercolor wobble=px wobblescale=px dry=0..1` (default 0 / 48 / 0 = the W1 image, both branches skipped).
  wobble offsets every colour/depth lookup by a smooth offset field of scale wobblescale (Bousseau 2006 sec. 4
  "wobbling", noise instead of a paper gradient); dry lets the paper colour show where a finer paper octave lies under
  a threshold that grows toward edges (MNPR dry brush, our threshold rule; values in the 2026-11-24 fix below). ToonApp "Toon Shading" tab
  has a Watercolor section (checkbox + every parameter). Paper still screen-fixed; halftone P2 is done (Toon P2
  below); paper temporal coherence waits for a user decision (task 20261123-watercolor-paper-coherence).
  Run 2026-11-24 (ToonApp Release, headless, pipe; Build/tmp/verify_w2/): wobble=0 dry=0 equals plain
  `render.watercolor 1` bit for bit (imgdiff changed 0%). wobble=4 wavers edges but shows a ~5 px vertical step on
  the horizon near x=130 and blocky steps along the bottom band (cause unidentified). dry=0.6 also scatters white dots
  over flat areas; dry=1 replaces every outline with a 2-4 px white rim (edge darkening gone): the dry threshold
  (reaches dry x 0.6 on edges) is the suspected cause, not tested. Task back to todo. The ToonApp UI was not looked at.
  Fix 2026-11-24 (shader only, dxc ps_6_0 -WX compiled; run below): wobble = per axis three plane waves in fixed
  non-axis directions (wavelengths 2 / 2.9 / 4.3 x wobblescale, `WobbleOffset`) instead of the value noise, whose
  smoothstep ramps between lattice values and axis-aligned lattice were the suspected source of the steps (not
  proven; nearest-texel depth at the horizon or the edge clamp are other candidates). The wobble amplitude is capped
  at 0.35 x wobblescale so the offset slope stays < 1 (no fold-over). Dry threshold = dry x lerp(0.04, 0.35, edge)
  (hDry centres on 0.5) and a bare pixel keeps 15% of the pigment; estimated strongly non-linear in dry (full edge:
  ~12% bare at dry 1, ~0.5% at 0.5), not measured.
  Run 2026-11-24 (ToonApp Release, headless, same camera; Build/tmp/verify_w2b/, imgdiff vs `render.watercolor 1`):
  wobble=0 dry=0 still identical (0%). wobble=4: horizon and bottom band wave smoothly, no steps (crops at 2-4x);
  wobble=16 wobblescale=8: no doubled or mirrored edges. dry=1: changed 0.145%, outlines stay dark with white specks
  just outside them, flat areas clean. dry=0.6 / 0.5 change only ~70 / ~26 px (0.010% / 0.003%), i.e. invisible:
  the lower half of the slider does nothing, so the dry curve needs another pass (task back to todo).
  Dry curve 2026-11-24 (shader only, dxc ps_6_0 -WX compiled; run below): hDry is ~N(0.500, 0.127) (Python replica of
  the shader noise, 1264x681, cell 3 px), so it is mapped through that normal CDF (tanh approximation) to a uniform u,
  and a pixel is bare where u < dry x 0.127 x edge^3. The bare share is now linear in dry: full edge 2.8 / 6.4 / 9.9 /
  13.5% at dry 0.25 / 0.5 / 0.75 / 1 (old rule: 0.24% at 0.5, 12.7% at 1; replica), edge 0.5 1.6% at dry 1 (normal
  integral; old 0.46%); not counted on screen. edge^3 instead of edge^2 keeps mid edges (~2.8% at edge 0.5) from specking.
  Run 2026-11-24 (ToonApp Release, headless, same camera; Build/tmp/verify_w2c/, imgdiff vs `render.watercolor 1`):
  dry 0.25 / 0.5 / 0.6 / 0.75 / 1 -> changed 0.031 / 0.072 / 0.087 / 0.114 / 0.156% (about linear; dry 0.5 = 46% of
  dry 1). dry 0.5 shows white specks along the cube/sphere outlines (crop_compare.png, 3x); dry 1 keeps the dark
  outline with more specks. dry 0.6: 0 changed pixels in the sky (y < 220) and the floor band (y 470-640).
  wobble=0 dry=0 still identical (0%).
- Watercolor W3 Kuwahara wash (2026-12-06, ToonApp Release built and run headless, dxc ps_6_0 -WX compiled, Debug
  built but not run, DX12-only like W1): `render.watercolor kuwahara=px kuwaharaq=q` (`WatercolorSettings::kuwaharaRadiusPx` /
  `kuwaharaSharpness`, CB u_wc4.w / u_wc3.w; ToonApp "Toon Shading > Watercolor" sliders, the bleed sliders hide while the
  radius is > 0). A radius > 0 replaces the depth-aware disc bleed with a generalized Kuwahara filter (Papari et al.
  2007, 8 sectors, sector means weighted by 1 / (1 + s^q) relative to the smoothest sector, s the deviation in 8-bit
  units capped at 200; the first run used (1 + s^2)^(-q/2), changed after review and re-run with the same result) with the
  polynomial sector weights of Kyprianidis et al. 2010; edges, paper, granulation, wobble and dry brush stay as they were
  (the edge term still reads the unfiltered image). The Kuwahara taps ignore depth, so unlike the bleed a background of
  a similar colour can merge into the foreground. A UI radius between 0 and 2 runs as 2. Isotropic only: no structure tensor, so no anisotropic (stroke
  direction) variant; that needs a second pass. Radius clamps to 2..12 (command clamps, shader clamps too), q to 1..16
  (default 8, Papari's). Look values: sector zero crossing pi/4, centre overlap zeta = 2 / radius (2 px), gaussian
  sigma 0.4 radius. Cost: the first version looped the full (2r+1)^2 grid and Watercolor took 29.4 ms at radius 12;
  now the grid is at most 9 x 9 with taps radius / 4 px apart above radius 4. Measured in one run (GPU timings that
  run were inflated across the board: Fxaa 2.7-4.3 ms): Watercolor 1.89 ms bleed, 5.49 ms kuwahara=4, 5.50 ms
  kuwahara=12. Debug built (2026-12-06), not run. Image (Build/tmp/watercolor_kuwahara/Release/, crop_compare.png): r 4 splits the sphere shading into
  flat washes with sharp borders and no bleed halo; r 12 smears thin parts (arms show horizontal streaks, the face
  flattens); q 2 is softer. ToonApp's scene animates now (two shots of one setting differ ~2%), so kuwahara=0 could
  not be shown bit-identical to the bleed image; the bleed code itself only moved into an else branch. Check:
  `python -I .claude/scenarios/watercolor-kuwahara.py` (Windows Python). The ToonApp UI was not looked at.
