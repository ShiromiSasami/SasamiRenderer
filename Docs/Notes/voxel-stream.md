# ボクセルチャンクのストリーミングと窓投影

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

  `voxel.stream on [chunk=N] [voxel=V] [radius=R] [jobs=J] [boxes=0|1] | off | status | selftest` (6b stage 1, 2026-10-22, Discord:
  load camera-centred blocks asynchronously like VSM pages): `VoxelChunkStreamer` gathers the opaque triangles once, fixes an anchor
  grid (tight dims, edge chunks clamped) and buckets triangles per C^3 chunk; Tick loads chunks within Chebyshev radius nearest first
  as JobSystem jobs (VoxelizeSurfaceRegion, global placement, so chunk union == full grid), unloads past radius+1. Empty chunks load
  without a job (not counted in loads). `Debug::VoxelStreamOverlay` ticks it from the main camera and draws chunk boxes. selftest:
  mismatch=0 streamMismatch=0. Bistro 0.5 m C=32: ~5 ms per job (max 25), tickMs 0.02. CPU only; no wind window, no mesh
  streaming yet (stages 3-4 in TODO).
  Stage 2 (2026-10-22, built and run 2026-10-23 Release): `sdf=A` (1..chunk) voxelizes each chunk plus an A-voxel apron
  (triangles of every overlapping chunk bucket), runs the exact EDT on that box and keeps the chunk's SDF clamped to +-(A-0.5)
  (`ChunkSignedDistance`). Claim: equal bit for bit to the clamped full-grid SDF, because a feature within A voxels lies inside
  the apron box and anything farther clamps either way. selftest pass 3 (apron 3, all chunks) checks it: sdfChunks=60 sdfMismatch=0.
  Bistro 0.5 m sdf=4, camera at chunk (4,3,0) (top/edge, so fewer than 27/343 chunks): C=32 radius 1 -> 12 chunks, job 11.9 ms,
  sdfKB 1008; C=32 radius 3 -> 112 chunks, lastJobMs 20.8 max 37.7, sdfKB 11872 (float per voxel); C=64 radius 1 -> 12 chunks,
  job 104-134 ms, sdfKB 10176. sdf=0 was not re-measured in that run (stage 1: ~5 ms, max 25). Status adds sdfKB=. Chunks with no triangles in the apron box are filled with +limit without a job.
  Stage 2b (2026-11-19, task 20261119-voxel-stream-next): `voxel.stream on
  select=pair [hyst=0.25] [prefetch=1]` (FluidApp Release built, selftest not run yet; `VoxelChunkSelection::Pair`; default stays select=cube) keeps a 2x2x2 window: per
  axis the pair {L, L+1} whose shared face is nearest the camera (u in chunk units, L = floor(u-0.5)), kept while
  u stays in [L+0.5-h, L+1.5+h] (h clamped to 0.45, so the camera is always inside the pair; loadRadius/unloadSlack are
  ignored). prefetch: once the camera is in the half of the pair it last moved toward, the next layer on that side is
  loaded after the window and kept (Stats().reserved). Stats gain windowLo/Hi (the box `AssembleStreamedVoxelWindowBox`
  copies; `voxel.stream window` uses it in pair mode), wantedLoaded, reserved. WindFlowOverlay source=stream refuses a
  pair streamer (its window is the radius cube). selftest pass 5 sweeps one camera path with cube r1 slack1 and pair and
  prints cube/pair Loads, ResidentMax/Avg, Stalls (steps whose first Tick found a window chunk not loaded) and Mismatch
  (window vs full grid + clamped SDF). GPU voxelization of chunks: task 20261119-voxel-stream-gpu-voxelize.
  Stage 3a (2026-10-23, Release): `voxel.stream window [wind=x,y,z] [slabs=N]` (needs sdf=A) copies the loaded chunks within
  loadRadius of the camera chunk into one grid (`StreamedVoxelWindow`, `AssembleStreamedVoxelWindow`; fails with missing=N while
  any is not Loaded) and runs `ProjectedWindField` on it synchronously; the field is not kept. Floor wall only when the window
  touches chunk row y=0, other faces open (6a-4(d)); the SDF stays clamped (project mode only uses it for distance).
  selftest pass 4 (window around nearPoint and at the corner chunk) -> windowMismatch=0. Bistro 0.5 m C=32 sdf=4, wind 10 m/s +x:
  camera at y=45, radius 1 -> 96x42x64, assembleMs 0.9, projectMs 102 (98 iters, slabs 8) / 196 (53 iters, slabs 1);
  street level radius 1 -> 96x96x96, floor=1, assembleMs 4, projectMs 766 (262 iters, converged); radius 2 -> 160x106x160,
  projectMs 3849, 400 iters, NOT converged (too close to the 5 s timeout). The overlay does not use the window yet (stage 3b).
  Stage 3b (2026-10-23, Release, run on Bistro): `voxel.wind.overlay on source=stream` (project mode, needs `voxel.stream on sdf=A`)
  projects the wind on the streamed window around the camera chunk (`StreamedVoxelWindow`) instead of the voxel.scene grid. When the
  camera chunk changes, `AsyncWindowProjection` re-projects on the JobSystem (one job at a time; the old field stays in use until it
  finishes) with the old pressure shifted into the new window (`ShiftWindowPressure`, overlapping anchor voxels keep their value).
  The gust ramp is min(4, A-0.5) voxels because the window SDF is clamped. Bistro 0.5 m sdf=4 radius 1: 96^3, first projection
  720 ms / 258 iters (synchronous in Enable), a one-chunk move 731 ms / 233 iters with warmCells=589824, frames kept running.
  Each swap bumps Generation(). Stage 3c (2026-11-19, FluidApp Release built, NOT run): WindEffectsOverlay stops its
  effects only when `WindFlowOverlay::Session()` changes (Enable/Disable); on a swap alone `AdoptSwappedField` keeps
  smoke/petals (world-space, those outside the new window escape), moves the fire CA with `WindFireSpread::Rebase`
  (same lattice only: equal voxel size, whole-voxel origin offset; cells outside the new window are dropped) and
  re-uploads the GPU stepper field after a WaitForRhiIdle. status: fieldSwaps= lastSwapFireKept= lastSwapFireDropped=.
  Not handled: the `surface mesh` scene-model bounds stay those of the window at enable; burnt cells dropped by one swap
  come back Unburnt when a later window covers them again, so a round trip can burn the same place twice.
  S2 (2026-12-05, FluidApp Release run): in stream-window mode (`IsStreamWindow()`) smoke and petals no longer escape at the
  window edge: outside it they move in the uniform window wind (`WindVector()`) plus the run-time sources
  (`WindParticleStepParams::keepOutside`, CPU and WindParticleStep_CS alike), so a swap keeps them all. Fire smoke, flames
  and embers still escape. Outside the window the SDF Distance is the clamped edge sample, so collisions there are rough.
  Check: `.claude/scenarios/wind-smoke-runtime.py --launch` (selftest check 9 + status keepOutside=1 sources=1).
  S1 default (2026-11-17, FluidApp Release + Debug run): `voxel.wind.overlay on` now defaults to source=stream in project
  mode (curl keeps source=scene). With voxel.stream stopped, Enable starts it (`WindFlowOverlaySettings::stream*`, default
  voxel 0.5 chunk 32 radius 1 sdf 4, 4 jobs, boxes hidden; `voxel=/chunk=/radius=/sdf=` on the command) with
  `VoxelChunkStreamerSettings::hasExtraBounds` = camera +-256 m in xz, -4..+64 m in y unioned into the anchor grid, so an empty
  window exists around the camera (Start then also works with no triangles); Disable stops a streamer it started. A running
  voxel.stream is shared (ERR if it has sdf=0). The first projection runs on AsyncWindowProjection as well: Enable returns at
  once, `HasField()` / Field() / Sdf() / Occupancy() stay null until it lands (status ready=0/1, firstFieldMs). Past the extra
  box the window stays clamped to the grid edge, and the window advances from Draw (ImGui overlay), so not while the UI is
  hidden. Fire CA builds on `WindFlowOverlay::Occupancy()` (window grid, or the voxel.scene copy taken at Enable) instead of
  voxel.scene. FluidApp Wind tab "Wind around the camera" (speed, direction, voxel/chunk/radius, Apply, state, effects).
  Measured: no Bistro first field 231 ms (project 173 ms, 96x64x96), Bistro (street, 10 m/s) streamStartMs 166 (gather),
  first field 667 ms (project 508 ms, 241 iters); 4 window swaps during a 64-80 m camera sweep at ~97-98 fps (frame counts /
  wall time), empty windows project in ~24 ms (iters 0). source=scene vs the pre-change exe: overlay iters 194, voxel.wind run
  stats and fire surfaceCells 39965 identical. Some 96x64x96 Bistro windows hit 400 iters unconverged (solver cap, as before).
  Re-checked 2026-11-17 (same exes): voxel.stream selftest windowMismatch=0, voxel.wind / voxel.wind.fx selftest OK, Bistro
  street 5 swaps in 10.1 s at ~99 fps (simTime/frames), source=scene iters 194; Debug with the D3D12 debug layer (overlay +
  smoke + fire + one swap): only the pre-existing sev=2 id=1328/745/820/821.
  S3 scene mode (2026-12-07, task 20261108-wind-chunk-mesh-load, FluidApp Release run): `VoxelChunkStreamer::Start(drawItems,
  meshes, ...)` (used by `voxel.stream on` and the overlay's own streamer) no longer gathers a scene soup. The anchor grid comes
  from the union of the opaque items' world AABBs; each chunk load collects on the main thread only the items whose AABB
  (+-2 voxels for the bounds rounding) meets the chunk + apron box (`CollectRegionItems`), gathers their triangles
  (`GatherOpaqueWorldTriangles(items, meshes, indices)`, same vertices as the full gather) and the job keeps the triangles
  touching its region. `Tick(camera, drawItems, meshes)` diffs a `DrawItemSnapshot`: moved items mark the chunks under the old
  and new AABB (+2 + apron voxels) stale, a structural change (item count / mesh indices) marks every chunk stale. A stale chunk
  keeps its old grid and stays Loaded until the reload lands. A job still running when its chunk goes stale lands anyway and the
  reload is kicked after it, so an item moved every frame does not starve its chunks. Load serials: a result lands only when newer
  than the chunk's grid (this also fixes an older race: a chunk unloaded and wanted again while its old job ran took that job's
  result). With every job slot busy the scene-mode Tick stops walking the window (each emptiness test walks all items).
  `StartFromSoup` / `Tick(camera)`
  (StreamCase) stay soup mode. status adds items= (Start), kickGatherMs= kickItems= movedTicks= lastMoved= structural=
  invalidated= reloading=. selftest pass 6 (3 meshes, 5 items incl. transparent and a bad mesh index, voxel 0.25 C=8 apron 3):
  sceneItems=3 sceneChunks=180 sceneMismatch=0, moving one item invalidates 48 of 180 chunks (sceneKeptLoaded=1,
  sceneMoveMismatch=0), moving it on 16 Ticks without waiting gives sceneSlideMismatch=0 sceneDiscarded=0, adding an item gives
  sceneStructural=1 sceneAddMismatch=0. The default FluidApp scene is one item / one
  chunk at voxel=1, so the run only shows a move reloading it (invalidated=1). Not handled: the wind overlay re-projects only when
  the camera chunk changes, not when a chunk reloads (task 20261207-wind-overlay-reproject-on-reload); the anchor grid is not
  refitted when items move past it (they are clipped to it); items with dynamicVertices (skinned) are not followed; a mesh slot
  refilled with other geometry of the same vertex / index counts and bounds is not seen (`DrawItemSnapshot` compares counts, as
  for voxel.scene); a long move reloads the resident chunks inside the union of the old and new AABB, not only those at either end;
  the items are walked per chunk test (no spatial index). Bistro not re-measured. Check: `.claude/scenarios/voxel-stream-scene-mode.py --launch`.
