# エディタ UI とビューフレームワーク

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

- Editor UI (`Source/Application/Editor/`, Discord 2026-10-23, plan stages 0-5 in TODO.md): ImGui is now the upstream docking
  branch (1.92.0 WIP 19198, merge `4cf85ee54`; library files are CRLF). `ImGuiCoordinator` enables docking and draws a passthrough
  DockSpaceOverViewport every frame; multi-viewports are off. Stage 1: `EditorWindows` (owned by ApplicationCore, drawn as an overlay)
  shows `SceneHierarchyPanel` + `ObjectInspectorPanel`; hidden by default so existing captures do not change; Ctrl+E or `editor on`.
  Model TRS goes through `EditorTransformMath` (S*Rz*Rx*Ry*T, row vectors; decompose: scale = row length, det<0 negates x,
  gimbal folds roll into yaw) and `Mesh/SkinnedMeshComponent::SetModelMatrix`; static edits call `InvalidateRenderObjects()`.
  `editor selftest` -> checks=20. Seen on FluidApp Release only (Directional and Static 0 panels). Not checked: docking by mouse,
  editing values in the Inspector (the pipe cannot drive the mouse), ToonApp/PBRApp. Scene save: until 2026-12-06 a
  [static_model] kept only x/y/z (and the load-time uniform_scale), so editor rotation/scale were lost and FBX was saved as
  gltf; now it also writes `matrix =` (16 values, the component transform) and the real format, and load applies the matrix
  when present (`.claude/scenarios/editor-panels-scene-matrix.py`). Not saved: skinned models, the [instance] component
  rotation/scale.
  Stage 2 (2026-10-23, Release, FluidApp): a left click in the viewport (not over ImGui, drag < 4 px) picks via `EditorPicking`:
  Point/Spot lights first (within 12 px of their projected position, nearest wins), then models by world AABB of
  `Mesh/SkinnedMeshComponent::ComputeLocalBounds` (skinned = bind pose). A box the camera is outside of ranks by its entry t,
  one it is inside of by its exit t; ties go to the smaller box. AABB only, not per triangle, so Bistro's huge box also wins
  clicks on empty sky around it. `EditorSelectionOverlay` draws the local box (8 corners x model) as 12 orange background lines,
  no depth test; lights get a circle. `editor pick <x> <y>` does the same from the pipe; `editor selftest` -> checks=31.
  The Wind tab's "Click to place" also takes left clicks, so both fire when the editor is open (not handled).
  Stage 6 (2026-10-24, Release, FluidApp): `UI::UIPanelRegistry` (`Source/Application/UI/`) owns every ImGuiCoordinator window.
  `RegisterWindow` adds a one-tab panel (category "App"); `RegisterTab(window, category, tab, fn)` adds a tab to a named panel
  (TabbedPanel: one tab draws without a tab bar, so old windows look the same). FluidApp's Water/Smoke/Voxel-Wind tabs use it.
  While the editor is shown, `EditorMainMenu` draws a main menu bar whose Window menu toggles Hierarchy/Inspector and every
  registered panel by category. `editor panels` lists them, `editor panel <name> on|off` toggles one; selftest -> checks=38.
  PBRApp's PBRControlTabs and ToonApp's windows are not moved to RegisterTab yet (they still show, as plain windows).
  Stage 7 (2026-10-24, Release, FluidApp + Bistro): View menu / `editor view [lit|unlit|wireframe]` (`EditorViewMode`; UE
  "Viewport Modes": Lit = final image, Unlit = base colour, Wireframe = polygon edges). Unlit is the GBuffer Albedo debug view
  (Raster mode only). Wireframe is NOT UE's edges-only view: `WireframeOverlayRenderPass` redraws the opaque static items
  (`drawOpaqueItemsVertexPath`) as cyan lines over the lit SceneColor before PostProcess (fill WIREFRAME, cull none, depth bias 64 /
  slope 1, depth test without write), like Blender's overlay. It is inserted only while enabled. Not drawn: skinned meshes,
  transparent items, crowd, mesh-shader-only geometry; the PSO is DX12-only (null elsewhere, the pass does nothing). Bistro: ~100 fps
  lit -> ~49 fps wireframe (one extra full opaque draw). selftest -> checks=42.
  Stage 8 (2026-10-24, Release, FluidApp): Window > Content Browser / `editor content list|refresh|open on|off|add <relpath>`.
  `ContentAssetCatalog` scans `Assets/` recursively (no file watching; Refresh rescans) for .obj/.gltf/.glb/.fbx and builds a
  folder tree; `EditorModelSpawner` adds a StaticModel with a synchronous `LoadModel` (the frame blocks while it loads; a big file such
  as Dragon.obj 112 MB can exceed the 5 s debug-command timeout) 3 m in front of the main camera and selects it. Double-click adds;
  there is no drag-and-drop, no thumbnails, and glTF skins load as static meshes. Not checked: double-click by mouse (the pipe
  cannot drive it), FBX/glTF adds, whether scene.save keeps the new model. `editor content add Models/Bunny.obj` -> added at
  0,1.9,-7.06, outline shown. selftest -> checks=50.
  Stage 9 (2026-10-24, Release, FluidApp): Play/Stop button in the menu bar / `editor play [check] | stop | playstate`.
  `EditorPlaySession` captures an `EditorSceneSnapshot` (model matrices, point/spot light transform/colour/intensity/range/angles,
  camera orbit state, the directional light) on Play; Stop writes it back to objects still in the app's lists (matched by pointer,
  checked against the current lists before use) and calls InvalidateRenderObjects. While playing, panels are BeginDisabled, picking and
  the selection outline are off. No separate game world: particles, animation time and objects added while playing stay after Stop.
  `editor play check` (Play, move every model/light/camera and the sun, Stop, compare bit for bit): procedural scene values=26
  mismatch=0, with Bistro values=42 mismatch=0 restored=3. Clicking the button with the mouse was not tested (pipe only).
  Stage 10 (2026-10-24, Release, FluidApp, Discord "OK"): UE-style layout. Window titles are now "WorldObjects" (SceneHierarchyPanel; "Outliner" until 10c)
  and "Details" (ObjectInspectorPanel); class/file names are unchanged. `EditorDockLayout` builds the UE5 default arrangement with
  DockBuilder on the main dock space (`ImGuiCoordinator::GetDockSpaceId`): WorldObjects top right, Details below it, Content Browser along
  the bottom, central node left for the viewport. It builds only when the dock node is an empty leaf (so a layout saved in imgui.ini
  wins) or after Window > Reset Layout / `editor layout reset`. `EditorPlayToolbar` ("##EditorPlayToolbar") puts Play / Stop at the
  top centre of the central node (Stop is red with an orange "Playing"); the menu-bar Play button is gone. Since 2026-12-06
  `editor panels` / `editor panel <name> on|off` also cover WorldObjects/Details/Content Browser (category Editor,
  `EditorWindows::EditorPanelOpenFlag`). The 3D view still fills the whole window behind the docked
  panels (no render-to-texture viewport; TODO). Toolbar clicks by mouse were not tested (pipe only).
  Stage 10b (2026-10-24, Release, FluidApp, Discord "OK"): when the default layout is built (empty dock space or Reset Layout),
  every UIPanelRegistry window (FluidApp "Fluid") is docked as a tab in the Details node and Details is selected
  (node->SelectedTabId = ImHashStr("#TAB", 0, ImHashStr("Details")), ImGuiWindow::TabId). imgui.ini keeps that docking, so the
  app panels stay docked even after the editor is hidden; screenshots of FluidApp with an existing imgui.ini can change.
  Stage 10c (2026-10-24, Discord): the "Outliner" window is renamed "WorldObjects" (window name only). A dock layout saved in
  imgui.ini under the old name no longer applies to it; Window > Reset Layout rebuilds it.
  Stage 3 (2026-10-24, Release, FluidApp): `EditorGizmo` wraps ImGuizmo (`Libraries/ImGuizmo`, CedricGuillemet/ImGuizmo master
  `105e4fde`, 2026-10-10, MIT). T/R/S + Local/World on the play toolbar, Space cycles, `editor gizmo translate|rotate|scale|local|world|status`.
  Targets: models (TRS), point lights (translate), spot lights (translate/rotate), the directional light (rotate). ImGuizmo culls
  clip z < 0.001 as "behind the camera", and the engine is reverse-Z, so `BuildEditorGizmoProjection` swaps in forward-Z depth terms
  (x/y/w unchanged); passing proxy.projection draws nothing. The gizmo is disabled (grey) while io.WantCaptureMouse; a press on it
  is kept out of picking (`m_pressOnGizmo`). `editor gizmo status` also prints input=/wantMouse=/mouse=/hovered=: a grey gizmo in a
  pipe screenshot means the real cursor sat on an ImGui panel (seen: wantMouse=1), not a bug. selftest -> checks=70. Seen drawn in colour on Bunny (T/R/S); not checked: dragging (the pipe cannot
  drive the mouse), lights and skinned models, ToonApp/PBRApp.
  Next: add/remove/save (4), undo (5).
  GUI-1 (2026-11-03, PBRApp/CinemaApp Release run): every app starts with the editor shown (Edit mode). Since 2026-11-07
  (Discord "only the game-engine UI at startup") the visibility is NOT saved any more: the shared repo-root imgui.ini (every
  sample uses it) had `Visible=0` from one `editor off`, so all apps booted without the editor. `EditorStartupSettings` now
  only reads and drops the old `[SasamiEditor]` entry. Captures that must not show the editor send `app.ui hide` (golden.ps1 does).
  Maximize (2026-11-07, Discord, FluidApp Release run, Debug debug layer: only the pre-existing sev=2 id=1328/745/820/821):
  `UI::MaximizeState` (ImGuiCoordinator::Maximize(); target = MaximizeState::VIEW or a panel window name, applied at NewFrame)
  fills the work area with the 3D view (F11, view-tab "Maximize", Window > Maximize) or one panel (Shift+Space over it, Window >
  Maximize, `editor maximize view|off|<panel>`; Esc / Restore button restores). While active the dock space is submitted with
  ImGuiDockNodeFlags_KeepAliveOnly, so the docked windows keep their node and the layout comes back unchanged; the
  registry / EditorWindows draw only the maximized panel in one undocked full-work-area window ("###SasamiMaximizedPanel",
  `UI::BeginMaximizedWindow`), using the panels' new `DrawContents`. A maximized view resizes the view output (like a
  splitter drag); a maximized panel leaves the view at its old size behind an opaque window (it keeps rendering). Gizmo Space
  ignores Shift. Mouse/keys were NOT driven (pipe only); Build/keep/editor_maximize_normal/_view/_panel.png.
  Details migration (2026-11-12, terminal; run 2026-11-18 on PBRApp Release over the pipe: sun and camera Details
  drawn, undocheck mismatch 0): the directional light's Details is
  `DirectionalLightDetails` (angles, colour, intensity, shadow mode + VSM blur, projection, cascades/biases, contact
  shadows, Directional BRDF, light gizmo, skybox sun marker), the main camera's Details (and the view camera's) adds
  `CameraLensDetails` (exposure, lens flare incl. "Look at the sun", which turns the camera on screen, and the
  randomness); other cameras show a note instead, since both are renderer-wide. Main camera in every view since
  2026-11-18 (user decision, task 20261118-scene-view-exposure-details): the Edit/Scene view's editor camera is not in
  WorldObjects, so before that they were reachable only from the Game view (PBRApp Debug run: Scene view, Camera 0
  Details shows both; Build/tmp/task1118/). The sun gizmo moved to AppFramework (`DirectionalLightGizmo`, ApplicationCore overlay, hidden by
  default; PBRApp turns it on via settings `show_light_gizmo`, default 1, and `light.gizmo`). PBRApp lost its Lighting
  and Lens Flare tabs and the Rendering tab's Exposure / BRDF; SWRT directional shadow stays in Rendering.
  PBRApp's PBR Controls are RegisterTab panels (category PBR); so are ToonApp, NeuralShaderApp and RayMarchApp's windows (GUI-2a). `EditorDockLayout::AdoptFloatingPanels` docks each registry panel
  that is floating in a saved layout beside Details, once per run (`editor panels` prints dock=).
  GUI-2b undo (2026-11-03, CinemaApp Release run): `EditorUndoHistory` (100 entries of one object's before/after
  `EditorSceneSnapshot::CaptureObject`, restored by pointer after a list check) fed by `EditorEditRecorder` (one entry per
  gizmo drag or held Details widget; "before" is taken on idle frames). Ctrl+Z / Ctrl+Y, Edit menu, `editor undo|redo|undocheck`
  (undocheck: undo/redo round trip, bit compare -> mismatch 0). Off while playing. No add/remove/material undo.
  ED-0 add / delete (2026-11-05, Discord, PBRApp Release run): WorldObjects "+ Add" button, right click on empty space, and
  the main menu "Add" menu add Point Light / Spot Light / Camera 3 m in front of the view camera (`EditorSceneEditor`, Editor/)
  and select it; "Static Model (Content Browser)..." opens the browser. Right click on an entry / Edit > Delete / Delete key
  deletes the selection. Deletable: point/spot lights, cameras except the main camera, and static models the editor created
  (Content Browser adds, re-created by undo); app-created models are refused, since apps keep raw pointers to them (and to
  the main camera). Static model deletes WaitForGPU first. Undo covers add and delete: `EditorUndoHistory` Add/Delete entries
  hold an `EditorObjectRecipe` (kind + CaptureObject state + model path) and go through `IEditorObjectLifecycle`; a re-created
  object gets a new address, so entries are remapped (`EditorSceneSnapshot::RemapObject`). While an object does not exist its
  entries point at a heap placeholder the history owns (a freed address got reused by the next add and mixed entries up).
  A scene reload clears the history. `editor add point|spot|camera | delete | adddeletecheck` (add 3, edit, delete, undo all,
  redo all -> OK steps=9 undone=9). Build/keep/editor_ed0_add_ui.png. The add menu was not clicked with the mouse (pipe only).
  ED-2 stats overlay (2026-12-06, task 20261105-todo042, PBRApp Release run): `EditorStatsOverlay` (Editor/) draws
  "<fps> FPS  <ms> ms  GPU <ms> ms" in the top-right corner of the active view on the ImGui background list, drawn by
  EditorWindows::Draw before the visibility check, so it also shows with the editor hidden or playing; app.ui hide hides it.
  FPS / ms come from ImGui's averaged io.Framerate, GPU ms is the sum of GetGpuPassTimings (= `render.gputime` total, a few
  frames old, "--" while empty or on backends without timestamps). View > Show FPS, `editor stats [on|off]`; saved as
  "ShowStats=" under [SasamiEditor][State] in the shared imgui.ini (EditorStartupSettings), so it applies to every app.
  The FPS lines of ToonApp / FluidApp / CrowdApp / RayMarchApp / NeuralShaderApp / WaveApp and PBRApp's "Common" tab (FPS
  only) are removed; WaveApp keeps its update / push ms and the FLIP tank its step / push ms. Check: `.claude/scenarios/editor-stats-overlay.py` (toggle, ini
  write, relaunch reads it back). The overlay's look was not checked in a screenshot when it was added.
  Stage E1 (2026-10-29, idle-task, Release run on CinemaApp, Debug built; FluidApp Release built): `EditorMode` Game / Edit / Play
  (`EditorModeController`, ticked by ApplicationCore before the app's OnUpdate; `app.GetEditorMode()`). Game = editor hidden, as
  before. Edit = editor shown, not playing: the main camera shows the editor pose. Play: the game pose saved at Game -> Edit is put
  back (every Play starts from it). The editor camera is a second POSE of the main camera object, not a second camera object (the
  main camera must be an ECS camera, and ClearObjects would leave a separate one dangling); pose = position, yaw, pitch, distance.
  Hiding the editor while playing stops the play. Apps opt in through `IApplication::OnEditorModeChanged(app, from, to)` (default
  no-op, so other apps keep running in Edit). CinemaApp: Edit holds the ocean/day time (Cinema tab "Timeline (s)" scrubs the waves;
  the surf foam simulation keeps its state), Play starts at loop time 0 and `cinema.time start=H` (default 6), Stop brings the edit
  time back. `editor playstate` prints mode=. Checked over the pipe: edit time held (0.87 -> 0.87), play from 0, camera game pose in
  play / editor pose after stop / game pose after editor off; `editor play check` mismatch=0, `editor selftest` checks=70.
  View framework V1 (2026-11-02, idle-task, Release run on CinemaApp, all sample apps Release built) REPLACES the pose swap above:
  `Source/Application/Viewport/` `ViewportManager` (owned by ApplicationCore, updated right after EditorModeController::Tick) owns
  a standalone editor `Camera` (not an ECS object, so ClearObjects cannot leave it dangling; first Edit copies the game camera's
  pose/clip/speed). Edit -> Scene view (editor camera, ticked by the core), Game/Play -> Game view (the app's main camera, which
  the editor never moves). `UpdateMainCameraProxy` renders the active view; `GetMainCamera()` stays the app camera, while
  `GetActiveView()` (`EngineViewport`: kind, camera, client rect; full screen in V1), `GetViewCamera()` and `GetViewCameraProxy()`
  (old GetMainCameraProxy) are what is on screen. Picking, gizmo, selection box, wind/smoke/particle/voxel-stream overlays,
  camera.*, render.near/farclip, voxel camera commands, EditorModelSpawner and CinemaApp's key-from-camera / key pick use the view.
  Camera input: `SetCameraInputRedirect` (CameraInputBinding) sends every ConnectCameraInput binding to the editor camera while
  Edit; held keys are released on the camera that loses input (`Camera::ReleaseInput`). `editor playstate` / `camera.get` print
  view=scene|game. Checked over the pipe: edit camera moved to 0,5,-20 while the game camera stayed 19,1.3,-9; play -> game pose,
  stop -> editor pose back, editor off -> game; key-from-camera in Edit took the editor pose; play check mismatch=0, selftest 70.
  Not checked: mouse/WASD flying (pipe cannot drive input), other apps at runtime. The first frame after `editor off` can still
  show empty dock frames (seen once in a screenshot, gone a few frames later).
  View framework V2 (2026-11-02, idle-task, CinemaApp Release run, Debug run with the debug layer: 0 errors, all sample apps Release
  built, DX12 raster path only): while the editor is shown (and the UI is drawn), `ViewportPresenter` (ImGuiCoordinator::
  SetBackgroundDraw, runs right after the dock space, before every window) calls `Renderer::SetViewOutput(true, w, h)` with the
  dock central node's pixel size. The renderer then renders the whole frame at that size into `ViewOutputTarget` (DEFAULT heap,
  RTV, rests in COMMON == PRESENT): `RenderTargetPool::SetBackBufferOverride` makes GetBackBufferResource/Rtv return it, so tone
  map, FXAA, light shafts, lens flare, the SWRT copy and the scene-colour history all finish there. The swap chain buffer
  (GetSwapChainBufferResource/Rtv; used by the present transitions, BindMainTargets, the boot frame and the UI) is cleared to
  0.2 grey and gets only the UI, which samples the view texture (PRESENT -> PIXEL_SHADER_RESOURCE around the overlay) through
  `IUIRenderBackend::GetExternalTextureId` (DX12: two SRV slots, alternated on each replacement). A size change runs
  `Renderer::ApplyRenderSize` (the size part of ResizeViewport: GPU wait, m_viewport, OnResize, SSAO/GBuffer/RT output) like a
  window resize; ResizeViewport keeps the view size while the output is on. The camera proxy uses the view rect
  (`EngineViewport::BuildProxy`), so the aspect follows the dock. Captures: `backbuffer` (debug.screenshot, debug.record) is the
  view while it is on (CinemaApp: 1624x829 PNGs), `window` is the swap chain incl. UI, `view` only the view texture. Native
  DX11/Vulkan/GL frames, app.ui hide / record ui=0 and the editor hidden keep the old full-window path. CinemaApp fps ~95-100 both
  ways; selftest 70, play check mismatch=0. Dragging a dock splitter reallocates every frame (not measured; V2c in TODO.md).
  V2b-2 (2026-11-02, idle-task, CinemaApp Release run): a "Scene | Game" selectable strip (`ViewportPresenter::DrawViewTabs`, an
  undocked NoDecoration window at the view's top-left; real dock tabs would make the central node a window that eats the clicks
  picking and camera input need) picks the view. `ViewportManager::SelectView`: entering Edit selects Scene, entering Play selects
  Game; either can be switched in both modes; EditorMode::Game always shows Game. `editor tab [scene|game]` (applies on the next
  frame). cinema.record hides the UI, so it records the whole window as before.
  V2c (2026-11-02, idle-task): while the left mouse button is held, ViewportPresenter does not call SetViewOutput with a new size
  (no per-frame GPU wait / reallocation while dragging a splitter); the old-size image is stretched into the new rect and the
  camera aspect follows the rect. Resizes on release. `editor tab` prints rect= render= deferredFrames=. A real mouse drag was NOT
  tested (pipe cannot drive the mouse); without the button held rect == render (1624x829) was checked.
  V4 (2026-11-02, idle-task, CinemaApp Release run): `EditorPlaySession::SetFullWindow` (toolbar "Full" checkbox, `editor play
  full|view`) chooses where Play shows the game. Full: EditorWindows::Draw draws only the play toolbar (Stop) and ViewportPresenter
  stops presenting, so the frame renders at window size like Game mode. Objects created during Play are still NOT removed on Stop
  (V4b needs a user decision: apps keep raw pointers to models they create while playing).
  V3-1 (2026-11-02, idle-task, CinemaApp Release run, Debug run with the debug layer: 0 errors, other samples Release built):
  "Both" in the Scene | Game strip / `editor split on|off` halves the dock central node (4 px gap, same size each) and shows
  Scene left, Game right. The renderer keeps two view targets (`SetViewOutput(on, w, h, slots=2)`, `SelectViewOutputSlot`,
  `GetViewOutputResource/Generation(slot)`); `ViewportManager` alternates `RenderKind()` every frame and
  UpdateMainCameraProxy renders that view into its slot, so each view refreshes every other frame (~50 fps each at 100).
  Switching slots invalidates the scene-colour history and the SSAO temporal history, so temporal effects do not work while
  split; the SWRT reflection history is NOT invalidated (not checked visually). Simulations still step once per rendered frame.
  The UI backend keys external textures by slot (`GetExternalTextureId(..., key)`). Input, picking, gizmo and overlays go to the
  selected half (orange frame); the selection outline and gizmo are clipped to it. fps ~100 split or not (CinemaApp).
  V3-2a (2026-11-02, idle-task, CinemaApp Release run): `Renderer::Render` (RendererFrameGraph.cpp) is split into the per-view
  `RecordFrameView` (targets, callbacks, services, graph, scene-colour history; returns Recorded/GraphFailed/Aborted), the
  once-per-frame `StepFrameTailSimulations` (fluid/smoke/particles/crowd/frame compute hook/GI bake) and
  `PresentFrame`/`PresentFrameWithoutScene`. Behaviour is unchanged (still one view per frame). Calling RecordFrameView twice
  needs a per-view camera CB budget, the cluster frame update/compute submit once per frame, distinct GPU scope names and
  per-view histories/CSM first (V3-2b in TODO).
  V3-2b-1 (2026-11-02, idle-task, CinemaApp Debug debug layer 0 errors, PBRApp Release shadows seen): the light CB has
  `LightSystem::FrameResources::MAX_VIEWS` (2) 256-byte slots; write through `GetLightCBMapped()` and bind through
  `GetLightCBGpuAddress()` only (never `GetLightCBResource()->GetGPUVirtualAddress()`), `viewSlot` is set by RecordFrameView from
  `m_frameViewIndex`. The camera CB budget is multiplied by `m_frameViewCount`. Both are still 1/0, so nothing changes yet.

## Object Visible / Update flags (2026-12-07)
- `SObject` has two independent switches, both on by default and neither deleting the object: `IsVisible` / `SetVisible`
  (drawn, lights the scene, has a light icon, hit by `editor pick` / a click in the view; WorldObjects still lists
  and selects it) and
  `IsUpdateEnabled` / `SetUpdateEnabled` (advanced each frame). A hidden object keeps updating, and one with updates off stays
  drawn in its last state. Applied in `ApplicationObjectManagement.cpp` (`SyncModelsToRenderer`, `SyncSkinnedModelsToRenderer`,
  `SyncLightObjectsToRenderer`) and `EditorPicking.cpp`. A static model needs `InvalidateRenderObjects()` after `SetVisible`.
- The only per-frame update an SObject has today is the skinned model's animation, so Update changes nothing on static models
  and lights yet. Cameras show neither checkbox.
- Details shows Visible / Update checkboxes for models and point / spot lights; WorldObjects appends "(hidden)" / "(paused)".
  `EditorSceneSnapshot` carries both flags, so a checkbox click is undoable and Play / Stop restores them.
  `editor visible|update on|off` sets them on the selection; `editor status` prints `objVisible= objUpdate=`.
- Check: `python -I .claude/scenarios/sobject-visible-update.py` (PBRApp Release, 2026-12-07 PASS on every flag check).
- Not done: scene save / load does not store the flags (a reloaded scene shows everything). Code that walks
  `GetStaticModels()` itself (lightmap / surface-cache bakes, voxelization, mesh slicing) does not look at Visible.
  App-side per-frame code does not look at Update either (e.g. CinemaMotionActor::Update keeps moving its StaticModel).

## GI probe selection and SH view (task 20261031-todo227 V5, 2026-12-07)
- While the probe spheres are on (`render.gi probes 1 [radius=r]`, PBRApp "Show Probe Spheres"), a click in the view
  picks the nearest probe sphere the ray meets (`EditorPicking.cpp` PickEditorObject, after the light / camera icons
  and before models, regardless of occlusion). The selection kind is `GIProbe` with the grid index in
  `EditorSelection::index` (object stays null); a layout change that drops the grid point clears it
  (`SceneHierarchyPanel::ValidateSelection`).
- Details (`ObjectInspectorPanel::DrawGIProbe`) shows the grid / stored index and position, the back-face share and
  relocation offset (.w), a 64x32 equirect of the irradiance (+Y up, +Z in the middle, gamma 1/2.2 like
  DebugProbeGrid_PS) and the 9 coefficients. The SH is read back once per selection, when a bake ends and on
  "Read again" (`IrradianceProbeGrid::ReadProbeSh`, a GPU wait each time). `EvaluateIrradianceSh` is the CPU twin of
  `GI_EvaluateProbeSH`; `editor selftest` checks its band 0 / L1 terms.
- Commands: `editor select probe <grid index>`, `editor pick` prints `hit=probe index=<grid>`, `editor probe` prints the
  readback (`grid= stored= baked= pos= backface= offset= sh0..sh8= up= down=`).
- Check: `python -I .claude/scenarios/editor-gi-probe-sh.py` (PBRApp Release, about 3 minutes with the bake; 2026-12-07 PASS).
- Debt: the readback is D3D12 only (`GetD3D12CompatibilityResource`); DX11 / Vulkan / OpenGL show "Readback failed".
  Not done: no sphere preview (equirect only), probes are not listed in WorldObjects, the pick ignores occlusion.

## シーン形式 v2: 安定 ID と親子関係 (task 20261203-scene-format-v2-hierarchy, 2026-12-09)
- `SObject::GetId()` はオブジェクトごとの ID で、`ApplicationCore::CreateObject` が 1 から振る。ClearObjects でも
  カウンタは戻さないので、1 回の実行の中で ID は使い回さない。`GetParentId()` は親の ID (0 は親なし) で、
  変えられるのは `ApplicationCore::SetObjectParent` だけ。自分を祖先にするつなぎ方は断る。親を消すと子は親なしになる。
- ワールド変換は `ApplicationCore::ComputeWorldMatrix` (子の local × 親の world、行ベクトル)。local はモデルなら
  MeshComponent の行列、ライトとカメラは TransformComponent の位置だけ (回転は継がない)。描画では
  SyncModelsToRenderer が静的モデル ([instance] の配置ごとにも) に、SyncLightObjectsToRenderer がポイント / スポット
  ライトの位置に親の world を掛ける。親だけが動いたとき (Details でライトを動かすなど) は objectsDirty が立たないので、
  SyncModelsToRenderer が親を持つ表示中のモデルについて前回の親 world と毎フレーム比べ、違えば作り直す。
  親をたどるのはループで、深さの上限は無い。FindObjectById は線形探索なので、深い鎖や親付きモデルが多いと遅い (未計測)。
- シーンのヘッダは `# SasamiRenderer Scene v2`。[camera] / [static_model] / [instance] / [point_light] / [spot_light] に
  `id =` と、親があれば `parent =` を書く。保存されない親 (スキンモデル、パスの無いモデル、使っていないカメラ) は書かず、
  子は親なしで保存される。読み込みはヘッダを見ないので v1 はそのまま読め、ID は新しく振られ、すべて親なしになる。
  ID の無い節、重複した ID、壊れた ID (`12abc`、2^62 超) の節は、読み終えてからファイル中の最大 ID より大きい ID を
  振る (重複はログに出す)。ファイルに無い親はログを出して親なしにする。
- コマンド: `scene.objects` (`id:kind:parent:worldX,worldY,worldZ`)、`scene.parent <childId> <parentId|0>`。
- 確認: `python -I .claude/scenarios/scene-hierarchy-v2.py` (PBRApp Release、2026-12-09 PASS)。
- 未対応: エディタの WorldObjects は親子を木で出さず、Details のトランスフォームと Gizmo、ピッキング (EditorPicking) は
  ローカルの行列のままなので、親のある子は表示と違う場所で選ばれる。Play / Stop のスナップショット
  (EditorSceneSnapshot) と Undo は親子を記録しない。スキンモデルとカメラは親を無視し、スポットライトの向きも親に
  従わない。ID と親は ApplyCameraAndLights では読まない。

## アセットの GUID と .meta (task 20261203-asset-guid-meta, 2026-12-09)
- モデル (obj / fbx / gltf / glb) を読み込むと、`MeshComponent::AdoptLoadedMeshes` が `AssetMeta::EnsureModelMeta` を呼び、
  隣に `<file>.meta` が無ければ書く (`Source/Application/Loader/AssetMeta.cpp`)。中身は ini で、`[asset] guid` (CoCreateGuid、
  小文字 16 進 32 桁) と `[model] format` / `uniform_scale` (最初に読み込んだときの値)。既存の .meta は書き換えない。
  書き込みは `<meta>.<pid>.tmp` に書いてから上書きしない MoveFileExW で置くので、途中で切れた .meta は残らず、
  先に置かれていればその GUID を使う。インポート設定は記録するだけで、読み込みにはまだ使わない (シーン側の値を使う)。
- .meta は Unity と同じく Git に含める (GUID がクローンごとに変わると保存シーンの guid が引けない)。`.gitignore` の
  `*.meta` に例外 `!/Assets/**/*.meta` を足した。分割 FBX (Bistro) の .meta は `BistroExterior.fbx.meta` 1 つ。
- シーン保存は [static_model] / [instance] に `path` と並べて `guid =` を書く (版は上げない)。読み込みは
  `AssetMeta::FindPathByGuid(guid, path)` で、path の .meta が同じ GUID で本体もあればそのまま、無ければ Assets/ を
  再帰走査した索引から引き、引けなければ path に戻す。走査は最初に引くときと、GUID が見つからない / 索引の場所の
  .meta が別の GUID か本体が無いときに行う。本体の無い .meta は索引に入れない。同じ GUID が 2 つあれば先に見つけた方を
  使い、ログに出す。guid の無いシーンは走査しない。ログ: `[AssetMeta] index: N guids from M .meta files`、
  `[Scene] guid G resolved to P (scene path Q)`、`[Scene] guid G not found under Assets/, using path Q`。
- 確認: `python -I .claude/scenarios/asset-guid-meta.py --build [--config Debug]` (PBRApp、Release / Debug とも
  2026-12-09 PASS)。Fox を `Assets/_scenario_asset_guid/a` にコピーし、.meta の作成、2 回目の同一 GUID、保存、
  b/ へ移したあとの読み込みを確かめ、最後にフォルダを消す。別の PBRApp が動いていると NG になる。
- 未対応: テクスチャなどモデル以外のアセット、エディタからの GUID 発行や .meta の編集、アセットを移したときの
  シーン側 path の書き換え (次の保存で新しい path になる)。走査は Assets/ だけで、外の絶対パスは path に頼る。

## エディタの風源・煙源 (task 20261205-editor-emitter-source-handling, 2026-12-10)
- 対象: `DynamicWindSources` の風源 (`fluid.wind add`、FluidApp の Tap to blow) と、煙グリッドのエミッタ 1 つ
  (`smoke.emitter`)。EditorObjectKind に `WindSource` (object は null、`index` が風源の id) と `SmokeSource` (object は null)
  を足した。
- WorldObjects に「Sources」の木を出し、`Wind #<id>` と、煙が有効なら `Smoke emitter` を並べる。風源が消える (寿命切れ、
  remove) か煙を切ると、ValidateSelection が選択を外す。
- Details: 風源は Position / Radius / Velocity / Lifetime を編集でき、Age は表示だけ。煙源は Position / Radius / Emitting。
- ギズモは両方とも移動だけ (ワールド軸)。ビューに四角いマーカーと `W<id>` / `Smoke` のラベルを描き、選ぶと半径の円を出す。
  クリックはライトやカメラと同じく 12 px 以内で拾う (EditorPicking)。FluidApp の WindSourceOverlay の矢印は別に残る。
- Undo と Play/Stop: EditorSceneSnapshot が風源を id で、煙源を 1 つの値として記録する。`CaptureObject` に `index`
  (風源の id) を足し、EditorEditRecorder が選択の index を渡す。age は戻さず、間に消えた風源は missing と数える。
  Play 中に足した風源は Stop で消えない (added と数える、ほかのオブジェクトと同じ)。
  Details で Lifetime を Age 以下にすると次のフレームで消え、Undo では戻らない (ツールチップに書いた)。
- コマンド: `editor select wind <id>` / `editor select smoke 0`、`editor status` に `id= pos= radius=`、`editor pick` は
  風源の id を index に出す。`editor undocheck` / `editor play check` は風源と煙源も動かして比べる。
- 確認: `python -I .claude/scenarios/editor-wind-smoke-sources.py [--build]` (FluidApp Release、2026-12-10 PASS、約 4 秒)。
- 未対応: WindEmitterSet の源 (`voxel.wind.fx <fx> add at=`、煙・花びら・火)、粒子エミッタ、風源と煙源の追加・削除・複製を
  エディタから行うこと (Undo 対象外)、シーン保存。ギズモの手動ドラッグとマーカーのクリックは目視でしか確かめていない。
