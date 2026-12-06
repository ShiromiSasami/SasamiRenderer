# CrowdApp と群衆 VAT / カリング

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- CrowdApp (`Sample/CrowdApp/`, 2026-11-03, Discord "crowd work goes in its own app", Release run, Debug built): the home of the
  crowd / mass-instancing work. A 420 m ground, default sun, window "Crowd" with three RegisterTab tabs. Crowd (`CrowdPanel`):
  spawns 5000 VAT Fox agents (half extent 30) once `CrowdSystem::IsInitialized()` (it initializes after IsRendererReady, so the
  spawn waits for it; never on non-DX12), then count/extent/height/seed, update off|cpu|gpu, GPU cull/frustum, LOD distances,
  force LOD, shadows and a blocking "Read Visible Counts". Instances (`InstancePlacementPanel`): one StaticModel per placement
  with SetInstanceTransforms, from `ScatterByDensity` on a procedural density image (radial x value noise) or `PlaceAlongSpline`
  on a fixed S-curve; Bunny x3 or the static Fox; mesh-shader checkbox. Particle Fox (`ParticleCharacterPanel`): the pchar.view
  UI, moved out of ToonApp (the overlay and pchar.* stay in AppFramework). The Fox VAT load/bake is shared as
  `App::LoadCrowdVatAsset` (Loader/CrowdVatAssetLoader). Checked over the pipe: 5000 agents, visible 4770, fps 100,
  pchar.view and scene.spline (239 bunnies) draw. The Instances buttons themselves were NOT clicked (pipe cannot). The sky was
  the 1x1 debug cube (no environment set) until 2026-12-06; OnInit now loads `Assets/HDR/citrus_orchard_road_puresky_4k.hdr`
  with `LoadSkyboxAsync` (same call as PBRApp; IBL stays off). Its look is not yet checked on screen.

- CrowdApp terrain and foliage (2026-12-06, todo234 CA-2 / CA-3): the 420 m box ground above is replaced by `CrowdTerrain`
  (`Sample/CrowdApp/CrowdTerrain.h`), a 257x257 height field of 4-octave value noise over 420 m (amplitude 6, seed 7, centre
  shifted to 0) drawn as one grid-mesh StaticModel. Each cell is split along the (x+1,z)-(x,z+1) diagonal like WaveApp's
  FlipHeightFieldMesh, and `HeightAt` interpolates on that triangle, so anything placed with it lies on the drawn surface.
  - Crowd on the terrain (DX12 only): `CrowdSystem::SetHeightField` uploads the heights as a structured float buffer;
    `CrowdRenderPass` binds it at t5 (root slot 6) in both the GBuffer and the shadow draw and passes resolution / minX / minZ /
    cell in `drawParams` rows 0-1. `CrowdVat_VS` `GroundHeight` mirrors `HeightAt` and adds it to world y. The simulation is
    untouched (posY stays 0, `crowd.sim both` still applies). The GPU cull sphere is moved to the height midpoint and widened
    by half the range (`CrowdCullInputs::groundMinY/MaxY`), so LOD distance uses the midpoint, not each agent's real y.
    `crowdapp.terrain [crowd=0|1]` reports resolution / cell / minY / maxY and turns the crowd's ground on or off.
  - Instances tab scatter / spline transforms add `HeightAt`. `scene.place` snapping does not see the terrain (it snaps to a
    BVH, which the StaticModel terrain does not provide there); not tested.
  - Foliage tab (`FoliagePanel`, `crowdapp.foliage selftest | place [seed=N] [extent=E] | clear`): one `PoissonDiskPoints` run
    at the smallest species distance, then `AssignFoliageSpecies` (`FoliagePlacement.h`; weighted pick, species in descending
    min distance, a hash grid keeps max(d_a, d_b) between any two kept points), then `ApplyPlacementRules` per species with the
    terrain as the surface. tree = cone, 6 m, slope <= 25, lower 80 % of the height range; rock = box, 2.5 m, aligned to
    the normal; bush = sphere, 1.2 m, weight 4, slope <= 35, upper 90 %. Spacing is decided before the slope / height
    masks, so a dropped tree still keeps bushes 6 m away (bare patches round steep spots). Per-species spacing lives only
    in CrowdApp (the generic `scene.place` has none).
  - The terrain height is drawn twice: `CrowdTerrain::HeightAt` (CPU, checked by `crowdapp.foliage selftest`) and
    `CrowdVat_VS` `GroundHeight` (GPU, only checked indirectly by the scenario's crowd on/off image diff). Change both.
    `CrowdSystem::Shutdown` drops the height field; CrowdPanel re-uploads it only on the first spawn and on
    `crowdapp.terrain`.
  - Check: `python -I .claude/scenarios/crowdapp-terrain-foliage.py [--build] [--keep <dir>]` (selftest 7 checks, terrain
    reply, crowd on/off image diff, foliage counts and determinism). Release passed in about 20 s; Debug not built.

- Crowd VAT (`Source/Renderer/Crowd/`): `BakeVat` bakes skinned clips into Vertex mode (float4 pos+normal per frame x vertex)
  or Bone mode (3x4 rows per frame x bone). Use a fresh `AnimationController` per clip, because a shared one leaks the previous
  clip's pose into channels the clip does not drive. Re-check with `crowd.bake selftest` and `crowd.bake vertex|bone`.
  Crowd sim (`CrowdStore` SoA, `StepCrowdCpu`, `GpuCrowdUpdater`): CpuSerial, CpuParallel (chunk 4096) and the GPU CS must stay
  bit-identical (`precise`, one op per statement, no mad). Re-check with `crowd.sim 100000 300 both` -> cpuMismatch=0 gpuMismatch=0.
  At frame times maxPosErr should be about 1e-5.
  Crowd draw (8c, built and visually checked 2026-10-20 in Vertex and Bone mode, gpu and cpu update): `CrowdVatGpuAsset` uploads bake tables, `CrowdSystem` owns update mode
  and spawn, `CrowdRenderPass` draws all agents with one DrawIndexed into the GBuffer, reading the agent buffer as a root SRV.
  Commands: `crowd.asset`, `crowd.spawn N`, `crowd.update gpu|cpu|off`, `crowd.status`, `crowd.material`. DX12-only
  (`GetRhiBufferGpuAddress` returns 0 elsewhere). Non-indexed glTF primitives get implicit 0..N-1 indices. `crowd.shadow 1` draws the
  agents into the CSM depth pass (`CrowdRenderPass::DrawShadowDepth`); the shadow pass records the pending GPU step first (`CrowdSystem::RecordPendingStep`), so it is no longer a frame late. Its shadow PSOs
  carry the native rasterizer bias via `RhiRasterStateDesc::depthBias/depthBiasClamp/slopeScaledDepthBias` (DX12/DX11/Vulkan; the
  OpenGL RHI path ignores the raster block). In cpu mode
  `GpuCrowdUpdater` retires the old agent buffer for a frame instead of destroying it in flight (that was a device removed).
  Crowd cull/LOD (8d, built and run 2026-10-20): the GPU step is recorded into the frame encoder
  (`crowd.step recorded`, default; `immediate` keeps the old submit+wait). `CrowdGpuCuller` (CrowdCull_CS: frustum + distance LOD,
  per-LOD compacted lists) feeds one `DrawIndexedIndirect` per LOD; LODs come from meshopt_simplify on the mesh welded
  by bind position and compacted to unique positions (`CrowdVatGpuAsset::Create`; indices mapped back to the first original
  vertex). Until 2026-11-16 the non-indexed Fox (1728 vertices, 290 positions) shared no vertices, nothing collapsed and the
  asset had LOD0 only (lodCount=1, so the shader clamped every agent to LOD0); now lod1Idx=864 lod2Idx=342. A shadow index
  buffer alone (duplicates left unreferenced in the vertex array) still collapsed nothing. LOD1+ use the first vertex's
  normal/uv at seams (a dark seam line shows on the back when LOD2 is forced up close). Commands: `crowd.cull`, `crowd.lod`,
  `crowd.step`. Params rings have 8 slots and assume fewer than 8 frames in flight (unverified). On DX12 SV_InstanceID excludes
  StartInstanceLocation, so the VS reads `g_visible[instanceId]` when `g_drawParams[0].x == 1`. Remaining debt: Cpu mode and
  `immediate` still stall every frame, no motion vectors.

- 群衆の HZB オクルージョン (2026-12-05、タスク 20261020-todo063、既定 off、DX12 のみ)
  - `crowd.cull occlusion on|off` で切り替える。on のとき `CrowdRenderPass::RecordOcclusionHzb` が、群衆より前に描いた
    深度 (GBuffer 深度) から `ClusterHzb` を同じフレームで作る。ClusterHzb は `CrowdSystem::OcclusionHzb()` が持つ。
  - 深度は DEPTH_WRITE から NON_PIXEL_SHADER_RESOURCE へ移して戻す。パスの開始時に深度が DEPTH_WRITE であることは前提で、
    2026-12-05 に Debug でシナリオを流し、デバッグレイヤーが既知の id (1328/745/820/821) しか出さないことを確かめた。
  - GPU カリングが使えない (culler 未初期化) ときは HZB も作らない。
  - `CrowdCull_CS` は視錐台判定の後で、包囲球を `IsSphereOccludedByHzb` (ClusterOcclusion.hlsli、VG-a と同じ判定) にかける。
    HZB は t1 の root SRV で渡し、近クリップは proj から `proj[14] / (1 - proj[10])` で取る。正射影のときは判定しない。
  - 群衆どうしは遮蔽しない。HZB は群衆を描く前の深度から作るので、群衆自身の深度は入っていない。前フレームの HZB を使う
    2 パス判定もしていない。
  - `crowd.status` には `occlusion=on|off` と、直前の Record で判定を走らせたかを示す `occlusionRecorded=0|1` が出る。
  - 2026-12-05 に Release で測った値
    - 真上 60 m から見下ろし、地面を 5 m 上げて群衆を覆うと、5000 体が 0 体になった。地面が y=0 のままなら 5000 体のままで、
      on と off のスクリーンショットの差は 0 px だった。
    - 斜めのカメラ (0,40,-60、pitch 0.6) では 5000 体が約 2600 体に減るだけだった。地面をかすめる角度では 2x2 texel の
      保守的な判定が遠くの地面の深度を拾い、遠いエージェントが残る。クラスタ経路も同じ判定を使う。
  - 確認: `python -I .claude/scenarios/crowd-hzb-occlusion.py [--config Debug]` (約 8 秒、ビルドは先に済ませる)。
  - 未確認: GPU 時間の増減は測っていない。遮蔽物の多いシーンでの効果と、Vulkan など他のバックエンドは対象外
    (DX12 だけのコードで、負債として残す)。
