# Repository Guidelines

Before changing a feature, open its note using the [feature notes index](Docs/Notes/README.md).
Record feature commands, measurements, history and known limits in the relevant note.
Re-measure historical results before relying on them.

## Tasks (`.claude/tasks/`)
- One Markdown file per task in `.claude/tasks/`; format and rules in `.claude/tasks/README.md` (front matter: title /
  status / agent / model / auto / priority / created / updated / source). Record new requests there, set status to
  doing when you start and done when you finish. TODO.md is retired (old copy: `.claude/tasks/archive/TODO-20261107.md`).
- Run a task automatically only when `auto: true` and `agent` is you or `any`. Work Hub (http://localhost:8796) lists them.

## Project Structure
- `Source/Renderer/` engine and renderer (static lib `SasamiRenderer.vcxproj`), `Source/Application/` app framework
  (`AppFramework.vcxproj`: editor, debug commands, gameplay, UI), `Source/Common/` math and shared code
  (Math / Jobs / Tools / Profiling / Boot are the module `Sasami.Common`, `SasamiCommon.vcxproj`: write
  `import Sasami.Common;`, never `#include` them; see `Docs/Notes/build-and-debug-tools.md`),
  `Source/NativeTools/` build / debug scripts and skills, `Sample/<App>/` sample apps (PBRApp, ToonApp, FluidApp,
  CinemaApp, CrowdApp, WaveApp, PerfLabApp, RayMarchApp, NeuralShaderApp, StylizedApp, ScriptApp, SwingApp, TestSceneApp, GameApp; one vcxproj each at the repo
  root; ScriptApp also needs the .NET 11 SDK).
- Shaders: `Shaders/` (repo root) HLSL grouped by feature, `{Feature}_{Stage}.hlsl`, entry points `VSMain` / `PSMain`.
- Assets: `Assets/` (loaded relative to the exe). Third-party: `Libraries/` only.
- Outputs: `x64/`, `Build/` (do not commit). Test outputs go to `Build/tmp/` only; keepers to `Build/keep/` (never
  cleaned). `Source/NativeTools/Debug/clean-temp.ps1` runs daily at 04:00 and ages out Build/tmp and caches.

## Build
- MSBuild: the toolset is v145, so use the VS 18 MSBuild (`C:\Program Files\Microsoft Visual Studio\18\Community\
  MSBuild\Current\Bin\MSBuild.exe SasamiRenderer.sln /p:Configuration=Release /p:Platform=x64 /m`); VS2022's fails
  with MSB8020. Close the running app first or the link fails with LNK1168. Faster: `Source/NativeTools/Compile/Build/build-app.ps1 -App <name>
  [-Configuration Release] [-Rebuild] [-CompileJobs N] [-NoPch]` builds one app and its two libraries, log in
  `Build/tmp/build_<App>_<cfg>.log`. Configs: Debug, Release, Release_DX11, Release_Vulkan, Release_OpenGL.
- PCH: every engine source force-includes `Source/SasamiPch.h` (windows.h with NOMINMAX, d3d12, STL; near/far macros
  emptied). Avoid names that clash with Win32 macros. `Libraries\` sources do not use the PCH.
- `Renderer.h` forward-declares render passes (`RenderEnginePasses.h`, held as `m_passes`): include the pass header you call, or
  `Source/Renderer/Runtime/RendererPasses.h` from Renderer*.cpp. Touching Renderer.h recompiles ~60 files.
- After an LNK1168 (exe still running) or a header changed mid-build, rebuild with -Rebuild: stale objects crash silently.
- Shader edits need no build: the app recompiles an HLSL whose .cso is older than it (or any include) and rewrites the
  .cso. Define / shader-model changes are not detected.

## Running and checking from WSL
- Launch only via `powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(wslpath -w Source/NativeTools/Debug/run-wsl.ps1)"
  -App <App> [-Configuration Release] [-Headless] [-VulkanValidation] [-Dx11DebugLayer]`. No ad-hoc launch scripts (they
  leave empty terminal windows). Close with `Source/NativeTools/Debug/close-app.ps1 -ExePath <exe> | -ProcessId <id>`.
- One instance per app before measuring; a second instance skews GPU timings and steals the debug pipe.
- Debug commands time out after 5 s and every later command then times out too: keep selftests and one-shot work well
  under that.
- Runtime checks: `.codex/skills/sasami-renderer-cli-test/SKILL.md` and `Source/NativeTools/Debug/test-cli.ps1`.
  CLI replies, captured PNGs, GPU timings and current-run logs are separate evidence; a PNG still needs looking at.
  Reusable check scripts go in `.claude/scenarios/`.
- The D3D12 debug layer exists only in Debug builds; a Release log proves nothing about validation. Known harmless
  messages: sev=2 id=1328/745/820/821 (and id=527 on render-size changes).
- DX12 runs on the Agility SDK runtime in `<exeDir>\D3D12\` (OS runtime if missing). After a TDR / DEVICE_HUNG look for
  `[DumpFile]` lines and the `.dxdmp` in `Build\tmp\dxdump\` (open in PIX); details and limits in
  `Docs/Notes/build-and-debug-tools.md`.
- `<exe>.log` gets an `[Exit]` line for every way the main loop ends; a log ending in teardown without one did not leave
  through the loop.

## Coding Style & Naming
- C++: 4-space indent, no tabs, UTF-8 without BOM, `#pragma once`. Types / enums `PascalCase`, functions and variables
  `camelCase`, compile-time constants `ALL_CAPS`. Files match the primary type. COM via `ComPtr<T>` with clear names.
- `SasamiEngine::Renderer` / `Application` / `Common` are inline namespaces: open them as
  `namespace SasamiEngine::inline Renderer::Voxel` (every declaration, or a TU that sees a plain one first fails).
- One class, one responsibility; split files that grow past ~1000 lines.
- Use the shared helpers (`Docs/Notes/shared-helpers.md`: Math::Dot3, ScopedPerfTimer, DebugCommandArgs,
  CameraInputBinding, IniDocument) instead of per-app copies.
- Matrices only through `Source/Common/Math/ViewProjection.h` (via `import Sasami.Common;`): row vectors, row-major, `mul(v, M)` in HLSL, left-handed
  view, reverse-Z (near 1, far 0), NDC +y up. Front faces are clockwise on screen: wind procedural meshes clockwise seen
  from outside. GL matrix uploads go through `UploadRowMajorMatrix4`. Details: `Docs/Notes/view-projection.md`.
- CPU reference vs GPU twin pairs that are kept bit-identical (`precise`, one op per statement) must stay so; each
  note names its check command (e.g. `voxel.selftest`, `crowd.sim ... both`, `hzb gpu`).

## Renderer policy
- Multi-backend (DX12 / DX11 / Vulkan / OpenGL) is the direction; DX12-only code is debt and must be stated as such.
- IBL is not used (`render.ibl` stays 0). Fix dark shading through the light setup, not by turning IBL on.
- Check toon work in ToonApp and fluid / smoke / wind work in FluidApp; PBRApp is PBR only.
- A rendering change needs an on/off control and an image diff before hypotheses about why it looks wrong.

## Testing
- No unit-test framework. Validate with Debug + Release builds, the D3D12 debug layer (+ GPU-based validation when
  needed), shader compilation with warnings as errors, selftest commands, and sample scenes.
- Golden baselines exist only for Debug (`Source/NativeTools/Debug/Golden/Debug/`).

## Commits & PRs
- Small, focused commits with an imperative subject (<= 72 chars), e.g. "Fix resource state transition for back buffer".
- PRs: summary / motivation, repro steps, screenshots, linked issues; x64 Debug and Release must build.
- Never commit `.vs/`, `x64/`, `Build/`, `*.user` or binaries. Requires Windows 10/11 SDK, VS with the v145 toolset,
  and "Graphics Tools" for the D3D12 debug layer.

## Evidence-Based Implementation
- Before renderer, graphics API, shading, lighting, ray tracing, GI, material or render-graph changes, write a short
  plan from credible prior art (papers, API specs, UE / established engines, vendor samples, maintained open-source
  renderers): what applies, what is unknown or speculative.
- Do not copy incompatibly licensed code; use it as a design reference only.
- Keep it buildable. Say what is missing and why when a feature is only partly done.
- Validate renderer changes with shader compilation, Debug / Release builds and a runtime check when possible.
- Mark untested, blocked or partial items explicitly in the feature note.

## Articles
- Article work follows `Source/NativeTools/Skills/article/SKILL.md` (including when articles may be edited).
