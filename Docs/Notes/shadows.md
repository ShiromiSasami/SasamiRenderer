# CSM と仮想シャドウマップ

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- CSM past the last split (2026-11-21, task 20260830-todo116, user option a; shaders compiled offline with dxc, NOT run):
  `ShadowVisibility` / `ShadowVisibilityVSM` (PBR_Shadow.hlsli) no longer return 1.0 when SelectShadowCascade gives -1;
  they sample the last cascade (fitted to its slice's bounding sphere, so it covers some ground past the split) and
  return 1.0 only outside its square or, there only, outside its reverse-Z depth slab [0, 1]. VolumetricFog's one-tap
  shadow (VolumetricFog_Common.hlsli) still treats -1 as lit (left out of the task's scope; aligning it also needs the
  depth-slab check, since the fog only tests uv). The ShadowCascadeIndex view keeps magenta for that region.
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
