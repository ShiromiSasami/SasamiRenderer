# PerfLabApp

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- PerfLabApp (`Sample/PerfLabApp/`, stage 0, 2026-10-25, Debug/Release build, run on Release): before/after measurement lab.
  `IPerfCase` (Prepare / RunVariant(Baseline|Optimized) -> PerfMetrics {cpuMs, gpuMs=-1, cpuBytes, gpuBytes, diskBytes, loadSec=-1} /
  Check / Release); `PerfCaseRunner` runs one variant step per frame (cold = first run, then warm runs; median/min/max), so long
  cases do not hit the 5 s debug-command timeout. `WritePerfCsv` -> `Build/PerfLab/<case>.csv` (dir found by walking up from the
  exe to "bin"). Commands: `perf.case list|run <case> [repeat=N]|all [repeat=N]|csv [dir]|status`, `perf.status`. ImGui panel
  "PerfLab" via RegisterTab. Only case so far: memcpy_1mb/64mb (byte loop vs std::memcpy; 64 MB: 18.5 vs 4.06 ms). GPU timing is
  not wired yet (later stages use `GpuTimestampProfiler`). Plan: stages 1-7 in TODO.md.
  Stage 1 (2026-10-25, Release): `MeshCodecCase` (meshcodec_bunny / meshcodec_sponza) welds, optimizes vertex cache + fetch, then
  meshopt-encodes (vertexcodec/indexcodec from meshoptimizer 8f0c87b, added to Libraries/meshoptimizer). Baseline = memcpy of the raw
  buffers, Optimized = decode. Sponza: 11717.5 -> 4256.8 KiB (2.75x), decode ~2.7-3.0 ms vs memcpy ~0.7-0.9 ms. The index codec
  rotates vertices within a triangle (winding kept), so Check compares indices up to rotation. Bunny.obj has no normals, so the
  loader's flat normals stop welding (14904 verts for 4968 tris). Quantization is stage 1b.
  Stage 1b (2026-10-25, Release, CPU only): `MeshQuantizeCase` (meshquant_bunny/sponza/bistro, `Cases/VertexQuantizer`) packs the
  48 B `Vertex` into 20 B (position unorm16 over the AABB, normal int16 octahedral, colour unorm8, uv half) and meshopt-encodes both.
  Baseline = decode of the 48 B stream, Optimized = decode of the 20 B one (both checked bit for bit against their source).
  One run each: bistro (repeat=2) 35.1 vs 15.0 ms (2.34x), sponza (repeat=3) baseline 1.96 ms, 1.96x (2.34x in an earlier run),
  bunny baseline 0.163 ms, 2.55x. Sponza GPU bytes 8851488 -> 3688120, encoded 4066435 -> 1770891.
  Errors: position <= half a step + 4 float ulp of the largest coordinate (sponza 0.0287 vs half step 0.0284 failed without the slack),
  normal <= 0.034 deg, uv rel <= 4.8e-4. uv rel is measured only for |uv| >= 2^-14: meshopt_quantizeHalf flushes smaller values to 0
  (abs error < 6.1e-5); Bistro has 18820 such components and read uvRelErr 0.926 before they were excluded. Not drawn: no GPU vertex
  format for the 20 B layout yet, so draw GPU ms is stage 1c.
  Stage 2a (2026-10-25, Release): `VertexCacheCase` (vcache_bunny / vcache_sponza): loader order vs meshopt VertexCache ->
  Overdraw(1.05) -> VertexFetchRemap; cpuMs is the reorder cost (sponza 32.9 ms). The figures of merit are `PerfMetrics::extras`
  (meshopt analyze*: acmr/atvr/overfetch/overdraw, also a CSV column). Sponza: acmr 0.813->0.818, overdraw 1.862->1.021,
  overfetch 1.000->1.150 (cause unmeasured). The glTF order is already near cache-optimal. Bunny has no shared vertices (acmr 3.0).
  Meshes load through `Cases/PerfMeshSource` (LoadWeldedMesh).
  Stage 2b (2026-10-25, Release): `GBufferDrawCase` (gbuffer_bunny / gbuffer_sponza) draws the loader-order vs reordered mesh as
  a StaticModel (mesh shader off; sponza puts the camera inside, bunny frames it) and takes the median of 60 frames of the
  OpaqueGBuffer scope (`<Tag>_<passIndex>`, RenderGraph.cpp) after kFrameLatency+30 settle frames. Multi-frame cases override
  `IPerfCase::StepVariant` (return false = call again next frame); the runner alternates baseline/optimized. extras: gpuMinMs,
  gpuMaxMs, otherGpuMs (sum of the other passes of the same frames, a control). The result is camera dependent and NOT usable as an
  A/B yet: the GPU sat at P5/P8 (525-675 MHz, light load) and run medians split into ~0.08-0.1 ms and ~1.2-4 ms groups; in the
  two P8 samples seen alongside nvidia-smi, Shadow and GBuffer both roughly doubled.
  Sponza: base 0.078 vs opt 0.096 ms (repeat=6), within that noise.
  Stage 2c (2026-10-25, Release): `GpuClockProbe` (nvml.dll loaded at run time; NVIDIA only, sampled on the CPU side, device 0 is
  assumed to be the render adapter, no LUID match) adds gpuClockMHz / memClockMHz (medians) and pstate (worst) to GBufferDrawCase;
  the runner drops warm runs whose pstate is worse than the best of both variants (`gpuExcluded=b/o`). SetStablePowerState is not
  used: it needs Developer Mode (device removal otherwise), which is off on this PC. Result (sponza repeat=6, one run): every warm
  run was P0 / 2850 MHz, yet the split stayed (base 0.078/1.448/0.078/1.451/0.078/0.078, opt 1.229/1.490/1.493/1.494/0.096/0.096),
  so the split is NOT a P-state effect. otherGpuMs read ~4.4 on fast runs and ~3.2 on slow ones, so time may be moving between
  timestamp scopes (a guess; cause unidentified). GPU A/B of the GBuffer pass is still not usable.
  Stage 2d (2026-10-25, Release): per-frame totals (frameGpuMs = GBuffer + every other timed pass) confirm it: on sponza
  repeat=10 the GBuffer scope read 0.078 or 1.45 ms run by run while otherGpuMs read 4.43 or 3.15 and the frame total stayed
  4.51-4.60 ms (base) / 4.66-4.70 (opt). So work slides across the scope boundary (the exact GPU mechanism is not identified).
  gpuMs of GBufferDrawCase is now the frame total; the scope value is kept as gbufferScopeMs (gpuMin/MaxMs are still the scope).
  Result: sponza 4.554 -> 4.680 ms (gpuSpeedup 0.973), bunny 1.498 -> 1.549 (0.967): the meshopt order is ~3% SLOWER for the
  whole frame (one run each; cause unmeasured; overfetch 1.00 -> 1.15 is a candidate, not checked). Do not quote one pass scope as an A/B.
  Stage 2e (2026-10-25, Release): GBufferDrawCase takes a `MeshReorderMode` (Full = cache -> overdraw -> fetch remap,
  NoOverdraw = cache -> fetch remap, CacheOnly = cache only, vertices untouched) and reports per-pass medians (`ms_<pass>` = all
  scopes with that tag summed per frame, `shadowGpuMs` = every Shadow* scope). Cases gbuffer_sponza_nooverdraw / _cacheonly.
  Sponza repeat=6, one run each: Full 4.237 -> 4.393 ms (gpuSpeedup 0.964; Shadow 3.808 -> 3.949, OpaqueGBuffer 0.077 -> 0.095,
  every other pass equal); NoOverdraw 4.234 -> 4.230 (1.000; acmr 0.798, overfetch 1.000, overdraw 1.849); CacheOnly 4.242 ->
  4.247 (1.001). So the slowdown comes only with meshopt_optimizeOverdraw, and ~90% of it is in the shadow passes (which the
  camera-independent overdraw sort does not target). Overdraw and the overfetch rise to 1.15 arrive together there, so which of
  the two (or the triangle order itself) costs the time is not separated. There is no command to turn shadows off
  (render.shadowdistance takes positive values only), so no shadow-off A/B was run. Bunny was not re-run.
  Stage 2f (2026-10-25, Release): `MeshReorderMode::OverdrawOnly` (cache -> overdraw, no fetch remap; case
  gbuffer_sponza_overdrawonly). Sponza repeat=6, one run each in one session: OverdrawOnly 4.222 -> 4.399 ms (0.960; Shadow
  3.789 -> 3.952, OpaqueGBuffer 0.077 -> 0.095; overfetch 1.215, overdraw 1.021), Full 4.222 -> 4.372 (0.966; overfetch 1.150),
  CacheOnly 4.225 -> 4.234 (0.998). Dropping the fetch remap does NOT bring overfetch back to 1.0: the overdraw triangle order
  itself raises it to 1.215 on the original vertex order and the remap only cuts it to 1.15, so this split cannot separate
  triangle order from overfetch. The difference between OverdrawOnly and Full is within run noise (one OverdrawOnly sample
  read P8 / 390 MHz). Next step: a shadow-off command for an A/B (2g in TODO).
  Stage 2g (2026-10-25, Release): `render.shadowcasters 0|1` (`Renderer::SetSkipShadowCasters`) swaps the static/skinned/cluster
  shadow draw callbacks for no-ops in RendererPassServices; the shadow maps are still cleared, so shadows vanish (checked by
  screenshot). Sponza, casters off, repeat=20, one run per case: frame GPU time split into groups by the Shadow scope (~1.12,
  ~2.33, ~4.65 ms with no casters drawn; cause unidentified) and pstate went 0/3/5/8 within a run, so the CSV median mixes groups.
  Within the ~2.33 ms group only (n=15-17 per variant, frame ms median [min-max]): Full 3.620 -> 3.662 [3.29-4.14],
  OverdrawOnly 3.872 -> 4.103, CacheOnly 3.616 -> 3.595. The spread inside the group (~0.8 ms) is larger than the
  differences, so with casters off the reorder A/B is not resolved; OverdrawOnly reading slower in both runs is the only
  repeated sign (unexplained). The ~4% loss seen with shadows on came mostly from the Shadow pass (2e/2f).
  Stage 3a (2026-10-25, Release): `TextureUploadCase` (texupload_bistro) uploads 12 Bistro DDS textures (4 each of BaseColor/
  Normal/Specular by name order; BC1/3/4/5/7 with a top mip that is a multiple of 4) either decoded to RGBA8 by
  `App::DdsTextureLoader::DecodeDdsMipToRgba8` (bcdec) or as raw BC blocks, through the new
  `IRhiDevice::CreateRhiTexture2DFromData` (mip chain; DX12 only, the default returns {} on other backends = debt). BC formats were
  added to `RhiFormat`. repeat=3, one run: cpuMs 141.0 (decode ~64 + upload ~72) vs 36.0 (upload) -> 3.92x; payload 106.7 vs
  24.0 MiB, disk 24.0 MiB. Draw GPU ms and image diff are not measured yet (3b).
  Stage 4a (2026-10-25, Release): `MeshLoadCase` (meshload_sponza / meshload_bistro) times a mesh parse
  (`App::LoadStaticModelUncached`, now exported from ModelLoader) against `StaticMeshCache::Load`; Prepare writes the cache if it
  is stale. Check = mesh count + FNV-1a digest of vertices/indices/transforms/texture paths (Vertex padding could make the digest
  unstable; not checked, it matched in both runs). One run each: sponza (repeat=3) 16.1 -> 10.9 ms (1.47x), bistro (repeat=2)
  1110 -> 136 ms (8.15x; the first cache read took 430 ms, cause unmeasured). The .smesh is larger than the source (sponza 12.4 vs
  9.7 MB, bistro 172 vs 120 MB). Mesh parsing alone is ~1.1 s on Bistro, so the 2026-08-23 "~9.2 s saved" is not reproduced at
  this level (what else it included is unknown). Time to first frame (LoadModelAsync) is 4b.
  Stage 4b (2026-12-06, Release): `ModelLoadCase` (modelload_sponza / modelload_bistro, `Cases/ModelLoadCase`) times
  `StaticModel::LoadModel` (blocking, main thread) against `LoadModelAsync` (JobSystem worker, adopted in
  `AsyncAssetLoadService::PumpCompletions`) from the request to the first StepVariant after the frame in which the model
  became Ready (CPU side; the GPU is not waited for). Every run calls the new `CpuTexturePathCache::Clear()` first, so both
  variants decode every texture; a path keeps its texture id across Clear, so SceneSubmitter's GPU texture is reused.
  Prepare loads the model once (drawn one frame, then deleted), so no timed run pays the GPU texture upload. Clear empties
  the process-wide cache, and a run that times out leaves its job's data behind; a failed run fails Check (its cpuMs 0
  still enters the median). Meshes come from StaticMeshCache in both. extras: maxFrameMs (longest gap between StepVariant
  calls = worst main-thread stall), maxFrameAt / readyAt (which gap that was: gap k ends at the k-th StepVariant;
  PumpCompletions runs before Game::OnUpdate, so gap readyAt holds the adoption and gap readyAt + 1 the render that
  first drew the model plus the next frame's update), frames, proxies. Check = same proxy count.
  2026-12-07, three runs (`.claude/scenarios/perflab-modelload.py --bistro`, one sponza-only): sponza repeat=3 sync cold
  625-656 / med 635-657 ms vs async cold 691-703 / med 694-724 ms, stall 636-667 vs 114-120 ms (60-62 frames);
  bistro repeat=2 sync cold 2917-3030 / med 3397-3427 ms vs async cold 3576-3601 / med 3660-3870 ms, stall 3041-3121 vs
  1820-1840 ms (176-180 frames, 1591 proxies). In every async run the longest gap was readyAt + 1 (the render that first
  drew the adopted model plus the next update), not a gap during the load or the adoption. So async does not shorten the
  time to the first frame (about 7-13% longer) but turns one frozen frame of the whole load into running frames plus one
  shorter stall right after the model became Ready (~0.12 s sponza, ~1.8 s Bistro; which part of that gap costs it is
  unmeasured, the first draw's mesh upload / proxy build is the candidate). The 2026-12-06 first measurement (sponza sync 787-897 / async 945-958 ms, stall 803 vs 155) was slower on
  both sides; a check run the same day saw sponza async take 1350 ms in 5 frames with one 628 ms frame (barely below
  the 641 ms sync one), which three later runs did not reproduce (cause unknown; the frame position was not recorded
  then). The scenario now requires the async stall below 0.75 of the sync one.
  Stage 5a (2026-10-25, Release, CPU): `BrickGridCase` (brickgrid_sponza_s512 surface, brickgrid_sponza_v512 surface|solid parity,
  brickgrid_bistro_s512) voxelizes at longest axis 512 (1 voxel padding), builds `BrickOccupancyGrid` (8^3 bricks) and checks that its
  Decode equals the dense words. Baseline = 4M dense lookups, Optimized = the same lookups through the bricks (half uniform, half
  within +-2 of occupied voxels, PCG32, equal hits checked). One run each, repeat=5: sponza_s 14.3 vs 25.9 ms (0.55x), 4266 -> 1637 KB
  (2.61x); sponza_v 13.4 vs 31.5 ms (0.43x), 4266 -> 1830 KB (2.33x); bistro_s 13.6 vs 18.3 ms (0.74x), 4347 -> 675 KB (6.44x).
  So bricks save 2.3-6.4x memory but make point lookups 1.35-2.3x SLOWER (extra indirection; cache effects unmeasured).
  buildMs ~43-51, decodeMs ~91-105, voxelizeMs 387 / 690 / 1146. The 2026-10-15 ratios (6.57x surface, 2.67x solid) used an
  unrecorded model, so they are not comparable. Chunk streaming residency/job ms is 5b.
  Stage 5b (2026-10-25, Release, CPU): `StreamCase` (stream_<scene>_c32_r<R>_sdf<A>, longest axis 384, camera at the AABB centre,
  4 jobs in flight). Baseline = full-grid voxelize (+ full EDT when A>0); Optimized = `VoxelChunkStreamer::StartFromSoup` (now public)
  then Tick+WaitIdle until every chunk within radius is Loaded. Check compares each loaded chunk with the full grid (and the clamped
  full SDF) bit for bit: mismatch=0 sdfMismatch=0 in all five cases. NOT equal work: baseline does the whole scene, optimized only
  the radius. One run each, repeat=3 (medians, ms): sponza r1 sdf0 233.9 vs 23.6 (27/624 chunks, 108 KB resident);
  sponza r1 sdf4 735 vs 109 (3564 KB vs 61361 KB full grid+SDF); sponza r3 sdf4 713 vs 521 (294 chunks, 33149 KB);
  bistro r1 sdf4 1283 vs 669 (27 chunks, startMs 95, maxJobMs 55); bistro r3 sdf4 1299 vs 2450 (196 chunks, 31% of the grid,
  yet ~1.9x SLOWER than the full run; per-chunk apron EDT/triangle re-bucketing are candidates, not measured).
  Stage 5c (2026-10-25, Release): `VoxelChunkStreamerStats` gains cumulative sumGatherMs (GatherRegionTriangles in KickLoad, on the
  Tick thread), sumVoxelizeMs, sumSdfMs (BuildChunkSignedDistance), sumJobMs, sumJobTriangles, sumRegionVoxels; StreamCase reports them.
  bistro r3 sdf4, one run, repeat=3: full 1307 ms (voxelize 789 + EDT 544) vs stream 2522 ms; gather 1315 ms serial on the main
  thread, voxelize 2266 ms and SDF 376 ms summed over 194 jobs (4 in flight). Jobs received 47.9M triangles in total, ~17x the
  scene's 2.83M (247k per job), because a region's gather takes every overlapping chunk bucket whole. So the apron EDT is not the
  cause; the serial gather and the duplicated triangles are (the split of voxelize time per triangle vs per voxel is not measured).
  Stage 5d (2026-10-25, Release): the gather now runs inside each job (`RunJob`), and `GatherRegionTriangles` keeps only triangles
  whose padded voxel box (`VoxelTriangleBox`, stored per triangle at bucketing when dims <= 65535) overlaps the job region, taking
  each from the first overlapping chunk only (no unique pass; sort kept for determinism). One run each, repeat=3, check ok,
  mismatch=0 sdfMismatch=0 in all five: bistro r3 sdf4 1328 vs 1089 ms (1.22x; 5c: 2522), gather 304 ms summed over jobs,
  jobTriangles 5.89M (5c: 47.9M), voxelize 1194, SDF 364, maxJobMs 55.9; bistro r1 sdf4 1300 vs 352 (3.70x); sponza r1 sdf0
  241 vs 23.9; sponza r1 sdf4 699 vs 60.7; sponza r3 sdf4 704 vs 357 (1.97x). Baseline and optimized still do unequal work.
  Stage 6 (2026-10-25, Release, DX12-only like the crowd): `CrowdCase` spawns 100000 Fox agents (Vertex VAT, height 1, step
  Recorded) in PerfLabApp's scene. crowd_update = Cpu vs Gpu update (cull on), crowd_cull = Gpu with cull off vs on. 60 samples after
  kFrameLatency+30 settle frames; gpuMs = frame total, cpuMs = wall dt, extras crowdScopeMs (Crowd_* scopes), visibleLod0..2.
  Draw calls are fixed by the design (cull off: 1 DrawIndexed, on: 1 DrawIndexedIndirect per LOD), not counted. One run each,
  repeat=3: update cpu vs gpu wall 30.8 vs 30.0 ms, frame GPU 26.8 vs 26.6, crowdScope 2.88 both (the CPU step does not show at this
  frame time); cull off vs on wall 37.5 vs 30.0, frame GPU 29.4 vs 26.5, crowdScope 5.98 vs 2.88, visible 36.3k all in LOD0
  (LOD1/2 got 0 because the Fox asset had only LOD0 then, fixed 2026-11-16 in the Crowd cull/LOD note; CrowdCase not re-run). gpuBytes = agents*64 is assumed.
  Stage 7 (2026-10-25, Release): before a finished case overwrites `Build/PerfLab/<case>.csv`, `ReadPerfCsvMedians`
  (`PerfCsvReader`) reads the previous file's median rows and `ComparePerfResult` (`PerfRegression`) forms now/prev per variant
  for cpuMs and gpuMs: ratio > 1+threshold = regressed, < 1/(1+threshold) = improved (threshold 10% by default,
  `perf.case threshold [pct]` or the panel's "Regression %"). The result line adds `vsPrev(cpu b/o gpu b/o) threshold= regress=`
  (`prev=none (...)` without a previous file); the table's "vs prev b / o" column (after Speedup) shows +/-% red/green, tooltip
  prev/now. Only ONE previous run is kept (the CSV is overwritten), so there is no history or noise model; memcpy_1mb at 1%
  flagged base/opt regressions in one run and none in the next (run-to-run noise exceeds 1% there).
