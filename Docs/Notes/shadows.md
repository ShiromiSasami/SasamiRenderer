# CSM と仮想シャドウマップ

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- CSM past the last split (2026-11-21, task 20260830-todo116, user option a; shaders compiled offline with dxc, NOT run):
  `ShadowVisibility` / `ShadowVisibilityVSM` (PBR_Shadow.hlsli) no longer return 1.0 when SelectShadowCascade gives -1;
  they sample the last cascade (fitted to its slice's bounding sphere, so it covers some ground past the split) and
  return 1.0 only outside its square or, there only, outside its reverse-Z depth slab [0, 1]. VolumetricFog's one-tap
  shadow (VolumetricFog_Common.hlsli) still treats -1 as lit (left out of the task's scope; aligning it also needs the
  depth-slab check, since the fog only tests uv). The ShadowCascadeIndex view keeps magenta for that region.
- Layered VSM (2026-12-06, task 20261103-todo233; Lauritzen & McCool, "Layered Variance Shadow Maps", GI 2008; user
  chose option 2): the Variance Shadow Map array (DirectionalShadowMode::Vsm / Vsm4) is now R16G16B16A16_UNORM instead
  of R32G32_FLOAT (same 4 x 128 MB, no extra memory). ShadowVSM_PS writes two layers, reverse-Z depth [0,0.5] in xy and
  [0.5,1] in zw, each warped to its own [0,1]; the blur filters all four channels; SampleShadowVSMCascade tests the
  receiver in its own layer with the min variance scaled by 4 (warp factor 2 squared). A caster in the other layer
  clamps to 0 / 1, so bleeding is limited to casters inside the receiver's layer. Toggle: `light.vsmlayers <0|1>`,
  editor "Layered VSM" (VSM modes), scene key `vsm_layered` (default 1); off writes plain (d, d^2) to xy, now in 16-bit
  (less precise than the old 32-bit float VSM). LightCB vsmParams.w carries the flag (it was an unused blur flag).
  Layers split depth evenly, not per scene. DX12 only (the VSM path is DX12-only debt). Check:
  `python -I .claude/scenarios/vsm-layered.py [--build] [--config Debug]` (CPU model of the warp + on/off image diff in
  PBRApp). Shaders compiled offline with dxc -WX; the runtime check and image look are NOT done yet.
- Virtual shadow maps (UE5 style, `Source/Renderer/VirtualShadow/`; NOT DirectionalShadowMode::Vsm, which is a Variance
  Shadow Map). Goal (Discord 2026-11-03): stop PBRApp's far shadows from being cut off past the CSM range. Stages V1-V5 in TODO.
  VSM-V1 (2026-11-03, CPU reference): one 16384^2 virtual map per clipmap level (128^2 pages of 128^2 texels, levels -1..15,
  half extent 2^l m, camera-centred, snapped to whole pages in light space, left-handed light basis), level = finest whose texel
  >= one screen pixel (+lodBias), page table = request flags then a deterministic allocation (levels fine to coarse, raster
  order) into a 64^2-page pool, no caching. Project/Unproject work relative to the level centre (the matrix path lost precision
  on fine levels). `render.vsm selftest` (checks=16) | `layout [height]`. Nothing renders with it yet.
  VSM-V2 (2026-11-03, idle-task, CrowdApp Release + Debug with the debug layer: no messages during the check, PBRApp built):
  `GpuVirtualShadowPageBuilder` + `Shaders/Compute/Shadow/VirtualShadowPages_CS.hlsl` (CSMark one thread per pixel writes
  request flags; CSAllocate one 1024-thread group scans the flags in index order, chunk counts + Hillis-Steele) is the GPU twin
  of MarkVisiblePages + VirtualShadowPageTable::Allocate. Equality by construction: level selection is integer
  (`VirtualShadowLevelMath.h`: ceil(log2(sqrt(x))) from the float exponent bits, `SelectLevelFromSquaredDistance`), Project
  multiplies by precomputed 0.5/radius and 0.5/depthRange, and the pixel reconstruction (`ReconstructMarkingPixel`) is spelled
  op by op in the same order with `precise`. `render.vsm gpu [w h]` (synthetic ground view, `VirtualShadowSyntheticView`,
  slanted + grazing light + a 64-page pool that overflows) -> flagMismatch=0 tableMismatch=0 allocMismatch=0 at 640x360,
  1280x720, 1920x1080; 1080p: 301 pages, one-shot gpuMs ~15-17 incl. upload/readback/wait vs cpuMs ~41. One-shot only:
  the frame path from the scene depth comes with V3. The page table is a structured uint buffer, not a texture yet. DX12-only.
  VSM-V3a (2026-12-06, task 20261103-todo231, PBRApp Release, one-shot like V2): `GpuVirtualShadowRasterizer` +
  `Shaders/Raster/Shadow/VirtualShadowRaster.hlsl`. One non-indexed draw, one instance per clipmap level, over a 16384^2
  viewport with no render target and no depth buffer; VSMain projects like `VirtualShadowClipmap::Project` (relative to
  the level centre), PSMain looks the texel's page up in the page table, returns on UNMAPPED_PAGE and does
  InterlockedMax of asuint(saturate(z)) into the pool (reverse-Z: nearer = larger, and non-negative floats order like
  their bits). Cull none, depth clip off (casters outside the slab are pancaked). The pool is a RWStructuredBuffer<uint>
  of (poolPagesPerAxis * 128)^2, not a texture (root UAVs take buffers only); a new
  `IRhiCommandEncoder::SetGraphicsUnorderedAccessView` (DX12 only) binds it to the pixel shader. `render.vsm raster [w h]`
  draws a +-2000 m ground quad and five boxes into the pool of the synthetic view's CPU page table and compares every
  pool texel with a CPU rasteriser (texel centres, barycentric depth, max): texels within the edge tolerance (1/32 texel
  for 16.8 snapping, plus the float error of clipping vertices far outside the level) are skipped, depths compared
  within 4e-6 + depth slope x tolerance. Slanted / grazing / overflowing pool at 640x360 and 1280x720:
  coverageMismatch=0 depthMismatch=0 strayWrites=0, skipped < 0.1%, maxDepthError <= 1.8e-5, one-shot gpuMs ~50-100 incl.
  the 64 MiB upload and readback. A shader shifted by one texel gives thousands of mismatches. Check:
  `.claude/scenarios/vsm-raster.py [--config Debug] [--build]` (Release about 15 s).
  VSM-V3b (2026-12-10, task 20261206-vsm-frame-casters, PBRApp Release): `render.vsm frame [0|1]` (default 0) inserts
  `VirtualShadowRenderPass` (Scene phase, before Lighting, so MeshShader / Crowd depth is in SceneDepth) and
  `VirtualShadowFrameRenderer` records each frame: page mark from the scene depth (`CSMarkScene`, same
  `ReconstructMarkingPixel` as V2), allocate, `CSClearPool` (one group per pool page, clears mapped pages to 0), copy of
  the counters to a 4-deep readback ring, then the scene's static casters through the existing shadow draw callback
  (`drawShadowItems`, one push of model x level VP per item, `allowAlphaMaskPipeline = false`) with
  `Shaders/Raster/Shadow/VirtualShadowSceneRaster.hlsl` (same PS as V3a, VS = `mul(pos, u_mvp)`), once per level.
  Only the levels from one finer than the finest to one coarser than the coarsest level requested 3 frames ago are
  drawn (all levels until the counters are valid; `frame 1` after `frame 0` starts over). `render.vsm status` -> `enabled= inGraph=
  initialized= frames= countersValid= levels= requested= mapped= poolPages= poolUsedPct= poolMB= geometryPixels=
  outOfRangePixels= levelsDrawn= cpuRecordMs= perLevel=level:pages,...` (counters are 3 frames old); exe.log gets
  `[VirtualShadow] frame renderer initialized` and `[VirtualShadow] frame=... levelsDrawn=` at frame 1 and every 240
  frames. The builder, rasteriser and frame resources are created once per device (first `frame 1` / `gpu` / `raster`)
  and `gpu` / `raster` reuse them (their PSOs used to leak per command). PBRApp default scene, 1280x720 headless:
  mapped=38 of 4096 pages (0.93%), 4 levels drawn (6..9), cpuRecordMs ~4.6. Check:
  `.claude/scenarios/vsm-frame.py [--config Debug] [--build]`. Limits: skinned / crowd casters are not drawn (the
  skinned callback binds its own PSO); the drawn level range lags 3 frames (a camera jump past the neighbour level
  leaves the new level's pages cleared for up to 3 frames); the readback / upload ring advances per Record and assumes
  fewer than 4 frames in flight and one view per frame (`m_frameViewCount` is never above 1 today); `frame 1` answers ERR
  when the sequence has no Lighting pass; per-item frustum culling uses each level's VP but
  no per-page culling; the camera CB budget reserves every level; ShadowRecord / `ShadowCascade[n]` log lines also
  count the VSM levels; no GPU ms yet; the pool is a buffer, nothing reads it yet (V4). DX12-only (debt).
- SWRT ReSTIR DI for point / spot lights (2026-12-03, task 20260801-todo197, PBRApp Release): `render.swrtrestirlighting <0|1>`
  (`RenderSettings::rasterSoftwareRayTracedReSTIRLightingEnabled`, default 0; reply `swrtRestirLighting= active=`).
  `SwrtReSTIRLightingRenderPass` (Scene phase, after OpaqueGBuffer, before Lighting) runs `SWRT_Shadow_ReSTIR_CS` on the raster
  GBufferNormal: M=4 uniform candidates, RIS, one traced shadow ray, stores (light index + 1, W * visibility) in the
  ReSTIRShadow texture. `DeferredLighting_PS` reads it at t23 while LightCB lightCounts.w bit 8 is set and shades that one
  light with its own BRDF * W in place of the point / spot loops for the first 512 / 256 lights (the rest keep the loops), so
  nothing is counted twice. active=1 only after a frame wrote the texture (SWRT BVH ready). No temporal / spatial reuse and no
  denoiser yet: 1 sample per pixel shows black speckles where the picked light is blocked. The light's mean-luma contribution
  in the Sponza corridor is 0.89x the raster loops (`.claude/scenarios/swrt-restir-lighting.py`, about 38 s). Raster point /
  spot shadow maps and contact shadows are not applied to the ReSTIR light (the traced ray replaces them). DX12-only.
- Spot / point shadow slots by importance (2026-12-04, task 20260825-todo189 step 1, PBRApp Release): the 8 spot / 4 point
  slots (`LightCBData.h` kMaxSpotShadows / kMaxPointShadows) now go to the lights picked by `SelectLocalShadowLights`
  (`LightSystemShadow.cpp`, survey and reasons in its comment): lights with zero brightness or whose influence sphere is
  outside the camera frustum are skipped, the rest ranked by intensity x max(color) x range^2 / distance^2 (1 with the
  camera inside). Before, the first lights of the list took them, so a light in view past the limit shone through walls.
  `render.localshadowslots [importance|order]` (debug only, not saved; order = old behaviour). `light.point list` shows the
  renderer's slot (`shadow=`, last frame in importance mode). Check: `.claude/scenarios/local-shadow-slots.py` (about 60 s;
  importance vs order 6.97% changed>8 vs noise 0.24%). Still a hard limit: lights past the slots stay unshadowed. Not done:
  shadow atlas with per-light resolution, refresh control for static lights, tiled / clustered light culling (follow-up
  tasks 20261204-local-shadow-atlas, 20261204-clustered-light-culling). Only DX12 Release was run; the selection is
  backend-independent CPU code but DX11 / Vulkan / OpenGL and Debug were not run. No hysteresis: a light near the cut
  can swap slots as the camera moves.
- Local shadow atlas (2026-12-09, task 20261204-local-shadow-atlas stage 1, PBRApp Release): spot and point shadows now
  share one 8192² D16 texture (128 MiB, `ShadowMapManager::EnsureLocalShadowAtlas`) in place of the 8 x 512² spot array
  and the 4 x 6 x 512² point array. `LightSystem::PlanLocalShadows` (`LightSystemShadow.cpp`) ranks the lights as before
  (spots now by the bounding sphere of the cone, Wronski's tight cone sphere, so a spot behind the camera facing away is
  out), gives a light that had a shadow last frame x1.25, and asks each one for a power-of-two tile from 64 to 2048 by its
  bounds radius / distance (Godot's positional shadow atlas and HDRP's shadow atlas pick sizes by screen size the same
  way). A size only drops below the last frame's once the ideal size is under 0.8 x it. A point light takes a 3 x 2 block
  of face tiles. `LocalShadowAtlas::Pack` shelf-packs the tiles; when they do not fit it halves every tile at the
  largest size and retries down to 64, then drops the lowest-priority lights. Caps are now 32 spots / 16 points (the
  light CB: `u_spotShadowAtlasRect` / `u_pointShadowAtlasRect` after `subsurfaceParams`). A light in view without a
  shadow (over the cap or not fitting) is logged once per change as `[LocalShadow] N light(s) in view without a shadow`.
  `render.localshadowatlas [on|off|selftest]` (debug only, not saved; no argument = `spots=a/b points=c/d overCap
  dropped shrinkSteps minTile maxTile` of the last frame). off = the old caps 8 / 4 at the 2048 tile, but the tiles
  shrink to 1024 to fit, so it is not the old 512² maps bit for bit. Check: `.claude/scenarios/local-shadow-atlas.py`
  (about 50 s, `--config Debug` about 2 min and also checks the D3D12 debug layer; 9 spots + 5 points in the Sponza
  corridor all shadowed, on vs off 15.0% changed>8 in the far arch vs noise 0.05%). Debug run 2026-12-09: debug layer on,
  no sev 0/1, only known sev 2 ids plus id=989 (CheckFeatureSupport) and id=1477 (a PSO with a DSV format and no depth),
  both at startup. `render.gputime` Shadow_0 there (includes the cascades, headless, one sample per run): on 36.9 / 37.8 /
  37.9 ms, off 34.9 / 33.0 ms (one off sample read 6.3 ms, an outlier). The old 512² arrays were not measured before the
  change, so there is no before / after figure. If creating the atlas fails, it is not retried and no light gets a
  shadow flag (logged as dropped). The camera CB budget (`RendererCameraBudget.cpp`) now reserves `GetLocalShadowViewBudget()` views per item.
  Not done: caching static lights (every shadow is redrawn every frame), the native DX11 / Vulkan / OpenGL backends
  (no local shadows at all), the CB cap (a StructuredBuffer would remove it). Debug + D3D12 debug layer: see the task file.
- Directional cascades as an atlas (2026-12-04, task 20260829-todo144, PBRApp Release): `render.shadowatlas [0|1]`
  (debug only, not saved; default 0 = the old Texture2DArray 4096² x 4, 256 MiB). 1 rebuilds the CSM as one Texture2D
  4096x10240 R32 (160 MiB) by shelf packing in `ShadowMapManager::ComputeCascadeRects`: c0 (0,0) and c1 (0,4096) at 4096,
  c2 (0,8192) and c3 (2048,8192) at 2048. The reply lists the plan and the live texture (`texture=atlas 4096x10240 MiB=160`);
  the rebuild waits for the GPU and logs `ShadowMapManager: directional shadow atlas 4096x10240 x1 slice(s), 160 MiB.`.
  Shaders keep `Texture2DArray` (the atlas is a 1-slice array view); LightCB `u_shadowCascadeAtlasRect/Info` give each
  cascade its UV scale / offset, slice, PCF texel scale (base / size) and a half-texel clamp, applied by
  `ShadowCascadeTexCoord` (`LightCB.hlsli`) in `PBR_Shadow.hlsli`, the volumetric fog and `BasicShader.hlsl` (cascade 0). In array mode they are the identity
  (rect 1,1,0,0, scale 1, no clamp), so the array path is unchanged. Rendering: one full clear (`Shadow.ClearPre`) and a
  viewport / scissor per cascade; the snapping texel of each cascade uses its own size. The cluster shadow HZB reads the
  cascade's rect through a new source origin (root constants 8 -> 10). VSM modes and the SWRT shadow stay on the array (the
  atlas request is ignored there). `debug.dumptarget shadow<N>` dumps the whole atlas. Check:
  `.claude/scenarios/shadow-atlas-layout.py` (about 60 s; from a wide pose array vs atlas 0.032% changed>8, Shadow pass
  0.94 vs 0.92 ms, one run, not a measurement). DX12-only (the DX11 / Vulkan / OpenGL shadow paths were not changed and
  were not run). A failed rebuild leaves the null SRV (as after Initialize), not the freed texture. Not done: the cluster shadow HZB with the atlas (`render.vgocclusion shadow 1`) is not covered by the scenario, the D3D12 debug layer (Debug build) on the 1-slice array SRV / DSV, the depth bias of the
  2048² cascades was not retuned, and the time saving was not measured.
- PCSS on the directional cascades (2026-12-06, task 20261030-todo045 P2): `render.shadowsourceangle <deg>` (debug only,
  not saved, default 0 = the old fixed-radius Poisson PCF; 0.5357 = the sun, UE's default DirectionalLight Source Angle).
  Plan from Fernando 2005 (PCSS) and UE's Source Angle: for a directional light the penumbra half-width is
  (blocker-to-receiver distance) x tan(angle / 2), so `ShadowPcssRadius` (PBR_Shadow.hlsli) averages the raw depths
  (`Load`, reverse-Z: larger = nearer the light) of the 16 rotated Poisson taps over the widest disk a caster up to the
  light plane could need, converts the depth gap to metres with 1 / |column 2 of u_lightVP| (orthographic, linear z)
  and to the cascade's texels with u_shadowCascadeTexelSize.x, and hands that radius to the existing 16-tap PCF. The
  radius never drops below the fixed PCF's and is capped at 24 texels (LightCB `u_shadowSoftParams`: x tan(angle / 2),
  y cap). The PCF bias grows with the extra radius x texel x tan(receiver incline) (in depth units) so a receiver
  tilted toward the light does not shadow itself under the wider disk. No blocker found keeps the fixed radius (a thin caster missed by the search still shades as before). Off for
  the SWRT shadow texture and the VSM modes (they do not go through SampleShadowCascade's PCF). Check:
  `.claude/scenarios/shadow-pcss.py [--build] [--config Debug]`. DX12 deferred / forward PBR only: the DX11 / Vulkan /
  OpenGL native mesh shaders keep the 3x3 PCF of NativeShadow.hlsli (follow-up 20261206-pcss-native-backends). Not done:
  spot / point PCSS (they keep 3x3 PCF), temporal stability of the 16-tap search at large angles, a default other
  than 0, and a per-light setting in the scene / editor.
- glTF MASK casters (2026-12-10, task 20261205-gltf-mask-shadow-remaining; the alpha-tested shadow PSOs themselves are
  from 2026-10-20, see gltf-loading.md): `render.shadowalphamask <0|1>` (default 1; Renderer::m_shadowAlphaMask, not
  saved) makes the CSM / spot / point callbacks draw MASK items with the plain, unclipped PSO for an on/off diff. The
  `[ShadowRecord]` log line (every 240 frames, static vertex path only) now counts them as `mask=`. Measured in PBRApp
  Release, default session, Sponza (3 MASK materials, cutoff 0.5): `render.meshshader 0` gives mask=230 per frame,
  and mask off makes 16,690-16,706 texels of the shadow3 dump nearer to the light, against 100 texels of noise between two
  dumps with the same settings (the scene animates); 1-3 texels are nearer with the mask on (within that noise).
  Check: `python -I .claude/scenarios/shadow-alpha-mask.py [--build] [--keep <dir>]` (about 40 s, PASS twice).
  ToonApp's VRoid avatar cannot show it: its two MASK hair textures have no texel with alpha < 0.5 (measured on the
  extracted PNGs), so mask on / off gave changedPx 0 in a face close-up and a floor-shadow view; the skinned MASK path
  therefore has no numeric check (it runs the same code as the static one).
  Shadow paths that still draw MASK casters solid (counted 2026-12-10):
  - Cluster / mesh-shader shadows (`render.meshshader 1`): `MeshShaderShadow_MS` has no pixel shader, mask=0 and the
    on/off diff stays in the noise. This matters most, since static opaque items go through it when the cluster path
    is on. Follow-up: step 5 of `.claude/tasks/20261209-merge-cluster-rest.md`.
  - VSM (DirectionalShadowMode::Vsm / Vsm4): `ShadowVSM_PS` writes moments with no alpha test and the pass calls only
    the static draw callback with allowAlphaMaskPipeline false (skinned casters are not drawn into the VSM at all). Not
    done: the VSM modes are DX12-only debt and not the default; a MASK variant would need a UV-carrying VS and a
    clip-then-moments PS. Left as is until VSM gets other work.
  - Tessellation shadows (`useTessellationPath`): the VS/HS/DS shadow PSO has no PS, allowAlphaMaskPipeline is false.
    Not done: it would need a DS that passes UV on and its own alpha-test PS. Whether any current asset is both
    tessellated and MASK was not checked.
  - Native DX11 / Vulkan / OpenGL: the colour pass clips the sampled alpha at a fixed 0.5 for every material
    (NativeMeshCommon.hlsli, Native/Dx11/NativeMesh_PS.hlsl) and the shadow depth pass has no PS (Dx11ShadowMap binds
    a null PS), so MASK casters are solid there too. Decision: pass the material's cutoff as part of the native shadow
    port, since it needs alphaCutoff in RhiBackendMeshDrawDesc and matching constants in three backends. Follow-up:
    step 6 of `.claude/tasks/20261209-merge-shadow-ao-native.md`.
