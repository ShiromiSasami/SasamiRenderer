# MegaLights-style stochastic direct lighting (design, not implemented)

Task: `.claude/tasks/20261103-todo232.md` (ML-0 = this design). Nothing below is implemented yet.

## Sources read (2026-12-10)
- Narkowicz, Costa, "MegaLights: Stochastic Direct Lighting in Unreal Engine 5", SIGGRAPH 2025 Advances course,
  slides with speaker notes: https://www.advances.realtimerendering.com/s2025/content/MegaLights_Stochastic_Direct_Lighting_2025.pdf
  (14 MB; read as text with `pdftotext -layout`, copy in `Build/tmp/megalights_src/`, not committed).
- Epic, "MegaLights in Unreal Engine" (page header says UE 5.9, tagged experimental):
  https://dev.epicgames.com/documentation/en-us/unreal-engine/megalights-in-unreal-engine
- Not read: the engine source (`Engine/Shaders/Private/MegaLights/*.usf`). The UE GitHub repository needs an Epic
  account link and was not reachable from this machine, so every shader-level detail below comes from the talk notes,
  not from code. Constants marked "talk" are the talk's numbers, not values checked in the source.

## What MegaLights does (from the talk)
Per pixel, pick a fixed number of light samples, trace one shadow ray per sample, shade the visible samples with the
normal analytic light evaluation, and denoise one diffuse and one specular signal for all lights together. Cost depends
on samples per pixel, not on the light count. Stages:
1. Sampling. Weighted reservoir sampling (Efraimidis 2006) over the candidate lights, weight `log2(lum(BRDF)) + 1`
   (perceptual; damps strong occluded lights). Candidates = every light on the pixel's *visible light list* plus every
   N-th light of the light-grid cell (N grows on history miss). Samples below an exposure-relative threshold are dropped
   and their ray given to something else. One STBN value per pixel, reused by sample warping (Ogaki 2021) and dithered
   sampling (Georgiev 2016) so the noise stays blue. Sampling may run at 1/4 resolution (checkerboard / 4-rooks,
   jittered, then stochastic bilinear upsample by depth and normal; history reused when no neighbour is valid).
2. Guiding. After tracing, the visible samples of each 8x8 tile form a sorted list (WaveActiveMin, Sousa 2016) with a
   small fixed size. Next frame the pixel is reprojected and reads the list by a stochastic bilinear pick of the 4
   nearest tiles. Visible lights and hidden lights go to two reservoirs; the hidden reservoir is clamped to 20% of the
   weight sum (relaxed when visible lights are dim; 50% on reprojection failure). Binary visibility was better than
   hit-ratio downweighting (penumbras need rays). Area lights carry a 2x2 visibility mask per list entry that
   reweights the 2D sample on the light.
3. Directional light: clamped to 50% of the local lights' weight sum when that sum is above a threshold. The docs leave
   it off by default (`r.MegaLights.DirectionalLights`) and recommend deferred + VSM for a strong sun.
4. Tracing. Screen trace first (HZB, Uludag 2014, thin thickness, about 20 cm, min of point and bilinear depth), then a
   world trace from where the screen trace stopped (avoids proxy self-shadowing), then optional alpha-test retrace,
   far field, VSM. Compaction between stages, 16x16 tiles. Duplicate rays to the same point are traced once.
5. Shading. Sum the weights of the visible samples per light, multiply by the light's pre-integrated (analytic)
   irradiance, so a stochastic light looks the same as a deferred one (Heitz 2018 splits shadow and shading the same way).
6. Denoiser (SVGF-like, Schied 2017). Albedo and EnvBRDF demodulated (Zhuang 2021). Temporal: 2 x R11G11B10F lighting
   with stochastic quantization in pre-exposed space, RGBA16F luminance moments, 5x5 neighbourhood in groupshared,
   variance clipping in YCoCg (Salvi 2016, Karis 2014), history weight cut by the distance to the box (the talk shows
   the code: `confidence = saturate(1 - length(|clamped - history| / max(extent, 0.1)))`). Spatial: one sparse,
   per-pixel rotated kernel after accumulation, only where variance / lighting is above a threshold, edge stops on
   depth, normal and variance; for the first 4 frames after disocclusion, more taps and tonemapped-space accumulation.
   "Shading confidence" (share of energy sampled from the visible list) lowers denoising where one light dominates.
7. Numbers (talk): PS5, 1080p, 1 spp, 941 area lights, 20-80 lights per pixel: 5.51 ms for all direct lighting.

## How this renderer differs
- Local lights: point and spot in `u_pointLights` / `u_spotLights`, looped per pixel by `AccumulatePointLights` /
  `AccumulateSpotLights` (`Shaders/Raster/Lighting/PBR/PBR_DirectLighting.hlsli:246-265`); no light grid
  (task `20261204-clustered-light-culling.md`, todo). Area lights are LTC rect / tube, max 16, unshadowed
  (`area-lights.md`).
- Visibility: no hardware RT requirement. The SWRT BVH already answers shadow rays (`TraceAnyHit` in
  `Shaders/RayTracing/SWRT/SWRT_Shadow_ReSTIR_CS.hlsl:149`). DXR exists but its light caps are 16 + 16. The local shadow
  atlas (`shadows.md`) covers 32 spots / 16 points. Screen-space: `ComputePunctualContactShadow`
  (`PBR_ContactShadow.hlsli:119`) is a fixed-step march, not an HZB trace; an HZB exists for culling (`HzbDownsample_CS`).
- An earlier stochastic path exists: SWRT ReSTIR DI (`render.swrtrestirlighting`, `shadows.md`), M=4 uniform candidates,
  RIS, one traced ray, shaded in `DeferredLighting_PS.hlsl:191-208`. No reuse, no denoiser. MegaLights replaces the
  RIS candidate step with guided WRS and adds the denoiser; the tracing and the "shade one picked light with
  `EvalPointLight(..., rasterShadows=false)`" parts can be reused.
- No STBN texture (only interleaved gradient noise in SSR). The temporal AA / upscaler is `TemporalAA_CS`
  (`render.upscaler`); MegaLights' sparse spatial kernel leans on TSR to clean holes, so check that it holds here.
- All of the above is DX12 only (SWRT is DX12 only). Other backends are debt from the start.

## Plan (stages; each one session)
- ML-1 Core without guiding or denoiser: `MegaLightsRenderPass` (Scene phase, after OpaqueGBuffer, before Lighting).
  Full resolution, N samples per pixel (1..4) by WRS over all point and spot lights, weight `log2(lum(BRDF)) + 1` with an
  exposure-relative cut, one screen trace then one SWRT ray per sample, output (light index, weight) per sample.
  `DeferredLighting_PS` shades the samples like the ReSTIR path and skips the loops. `render.megalights on|off
  [spp=] [shadow=0|1]`. Check: with `shadow=0` the mean of many frames matches the raster loops with shadows off
  (unbiasedness), image diff on vs off in the Sponza corridor with the 14-light setup of `local-shadow-atlas.py`.
- ML-2 Guiding: 8x8 visible light list (fixed length, sorted), reprojection, stochastic bilinear tile pick, hidden
  budget 20% / 50% on miss, every-N-th candidate stride. Check: noise (per-pixel temporal variance) vs ML-1 at equal spp.
- ML-3 Denoiser: shading moves into a CS writing demodulated diffuse / specular; temporal + spatial as above. Check:
  converged image vs ML-1 accumulated reference, ghosting under camera motion, GPU ms.
- ML-4 Area lights (LTC rect / tube, point on light + 2x2 mask) and the directional-light budget (off by default).
- ML-5 Downsampled sampling (4-rooks + stochastic upsample), duplicate-ray skip, light grid once the clustered culling
  task lands, volumetric fog injection.
- Not planned: alpha-tested retrace, far field, VSM visibility per light, front-layer translucency, hair.
