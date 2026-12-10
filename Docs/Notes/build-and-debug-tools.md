# ビルド・起動・終了ログ・一時ファイル

> AGENTS.md から 2026-12-01 に移した作業記録 (原文のまま)。数値・状態は書いた時点のもので、使う前に測り直す。

## Build, Test, and Development Commands
- Visual Studio: open `SasamiRenderer.sln`, select `x64` + `Debug` or `Release`, press `F5` to run the sample app.
- MSBuild (Developer Prompt):
  - Debug: `msbuild SasamiRenderer.vcxproj /p:Configuration=Debug /p:Platform=x64`
  - Release: `msbuild SasamiRenderer.vcxproj /p:Configuration=Release /p:Platform=x64`
- Runtime logs: check the Output window for D3D12 debug messages.
- Building (2026-11-03, Discord): every vcxproj imports `SasamiBuild.props` after SasamiPaths.props, which turns on /MP
  (MultiProcessorCompilation; `SasamiMpCount` limits the processes, 0 = all cores). `Source/NativeTools/Compile/Build/build-app.ps1 -App <name>
  [-Configuration Release] [-Rebuild] [-CompileJobs N]` builds only that app and its two libraries (incremental by default), logs to
  Build/tmp/build_<App>_<cfg>.log and prints the time. CinemaApp Release Rebuild: 594 s -> 132 s; no-op build 3.8 s; one .cpp in
  AppFramework 18 s; touching Renderer.h 69 s (64 .cpp recompile: it is included by ~49 sources, ApplicationCore.h by ~38).
  PCH (B-3, 2026-11-03): `SasamiPch.targets` (imported last in SasamiRenderer/AppFramework.vcxproj) force-includes
  `Source/SasamiPch.h` (StdFirst.h, windows.h with NOMINMAX, d3d12/dxgi, common STL; no project headers) with /Yu, built from
  Source/SasamiPch.cpp; Libraries\\ sources keep NotUsing + StdFirst.h. It undefines the near/far macros (FAR/NEAR made empty),
  because sources use them as names. Every engine source therefore sees windows.h: avoid names that clash with Win32 macros.
  `/p:SasamiPch=false` or build-app.ps1 -NoPch turns it off. CinemaApp Release Rebuild 128.5 s -> 67 s, Renderer.h touch
  69 -> 45 s, one .cpp 18 -> 14 s. No Unity build; no other machines for distribution (user, 2026-11-03).
  B-2a (2026-11-03): Renderer.h forward-declares the render pass classes it holds by shared_ptr; include the pass
  header you call into, or `Renderer/Runtime/RendererPasses.h` (all of them) from Renderer*.cpp. Inline Renderer accessors
  that dereference a pass belong in RendererPassToggles.cpp. Renderer.h touch 45 -> 34 s.
- DX12 shader edits without a build (2026-11-22, task 20260913-todo085, code reading only): every DX12 loader
  (RenderPipelineStateCache*.cpp, AtmosphereSkyGenerator, SkyCubemapGenerator, ReflectionProbeCubeFilter) reads
  `<exe>/Shaders/<rel>/<stem>.<entry>.<target>.cso` only while `IsCompiledShaderUpToDate` holds: the .cso exists and is
  not older than the .hlsl under the repo `Shaders/` and every `#include "..."` it reaches (recursive; an include that
  cannot be resolved counts as stale). Otherwise it logs "precompiled shader missing or stale, runtime compiling",
  compiles with DXC and writes the .cso. So editing HLSL and restarting the app is enough; within one run the blob
  cache keeps the first result. Only timestamps are compared: a change of defines or of the shader model is not
  detected (the model is in the file name and must match RendererShaderModel, see GetConfiguredShaderModel).
- Launching an app from WSL (agents): always use `powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(wslpath -w Source/NativeTools/Debug/run-wsl.ps1)" -App <PBRApp|FluidApp|ToonApp|...> [-Configuration Release] [-Headless]`.
  Do not write ad-hoc launch scripts that call `Win32_Process.Create` with a visible `cmd /c start "" <exe>`: each one leaves two empty Windows Terminal windows behind. `run-wsl.ps1` starts the console hidden and the app with `start /b`.
  Vulkan validation (2026-11-24): `-Configuration Release_Vulkan -VulkanValidation [-ValidationLog <path>]` sets
  VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation and logs errors/warnings to the file (default Build\tmp\vvl\<App>_<time>.txt,
  path printed); environment variables of the caller do NOT reach the app, so pass them through run-wsl.ps1 only. The file
  may stay 0 bytes until the app exits. After vkCreateInstance `<exe>.log` gets `[Vulkan] instance layers:
  <names|none> [missing=...] validationDll=0|1 messenger=0` (VulkanGraphicsDeviceSetup.cpp LogInstanceLayers: the
  VK_INSTANCE_LAYERS request split into available/missing, plus GetModuleHandle of the layer DLL; the app creates no
  debug messenger), so an empty log with validationDll=1 means the layer ran and reported nothing. Close apps with `Source/NativeTools/Debug/close-app.ps1 -ExePath <exe> | -ProcessId <id>`
  (posts WM_CLOSE to the app window even when -Headless hid it, Stop-Process after -TimeoutSec, prints
  `close pid= method=wm_close|forced|gone`): taskkill without /F did not close -Headless apps (2026-11-24). `Source/NativeTools/Debug/vvl-summary.ps1 -Path <file>`
  counts the messages per VUID. `-PrintCommand` prints the cmd.exe line without starting anything.

- Exit trail (2026-11-18, task 20261110-pbrapp-silent-exit): every way the main loop ends writes an `[Exit]` line to
  `<exe>.log`: `RequestQuit from <file>:<line> (<function>)` (std::source_location default argument, so app call sites
  need no change), `WM_SYSCOMMAND SC_CLOSE` (title bar / Alt+F4 / taskbar), `WM_CLOSE received (<sender>)` (taskkill
  without /F posts it with no SC_CLOSE before it), `WM_QUERYENDSESSION/WM_ENDSESSION` (CLOSEAPP = Restart Manager),
  `WM_DESTROY`, `WM_QUIT`, each with `t=<GetTickCount64 ms>`, then `[Exit] main loop ended: first reason=... sceneFrames=N`
  (session queries and a WM_ENDSESSION with wParam FALSE are logged but never become the first reason). A log that ends in teardown
  with none of these did not leave through the loop. Checked on PBRApp Release with taskkill and a posted SC_CLOSE.
- Crash dump (2026-12-08, task 20261205-crash-handler-minidump): `Source/Application/CrashHandler.h`, installed by
  RunApplication, writes `<exe>.dmp` next to `<exe>.log` (overwritten by the next crash) and appends
  `[Crash] code=0x... address=... thread=N dump=<path> written=1 error=0x00000000` to the log; a crashed run has this
  line instead of `[Exit]`. A thread started at install writes the dump, so stack overflows (0xC00000FD) get one too.
  Not caught: runs under a debugger, abort() / std::terminate / CRT invalid-parameter and purecall, and anything that
  replaces the filter later (unchecked for ScriptApp's .NET runtime). `app.crash <av|stack>` crashes on purpose;
  `.claude/scenarios/crash-handler-minidump.py [--build] --launch` checks both kinds on PBRApp Release in about 20 s.
  The scenario also opens each dump in cdb (SDK debuggers, or `amd64\cdb.exe` in the WinDbg Store package) with
  `-y <exeDir> -c ".ecxr;kn 40"`; on 2026-12-10 the stacks resolved to `RegisterAppCommands` (av) and `OverflowStack`
  (stack) with the Release PDB. Visual Studio itself was not opened (it uses the same PDB).
- GPU dump on TDR / DEVICE_HUNG (2026-12-09, task 20261116-dx-dump-files): DX12 devices are created through the Agility
  SDK 1.620.2 runtime (`<exeDir>\D3D12\D3D12Core.dll`, NuGet `Microsoft.Direct3D.D3D12`) via
  `ID3D12SDKConfiguration1::CreateDeviceFactory` in `Dx12GraphicsDeviceInit.cpp`; without the folder the OS runtime is
  used and one `[Agility] SDK ... not used` line is logged. `Source/Renderer/Diagnostics/GpuDumpFile.{h,cpp}` then checks
  `D3D12_FEATURE_DUMP_FILE`, attaches an app blob (frame number, last 64 RenderGraph pass names, last debug command) and
  copies the `.dxdmp` to `Build\tmp\dxdump\` (move it to `Build\keep\` to keep it); open it in PIX. Log lines:
  `[DumpFile] enabled: driverTier=N ...` / `[DumpFile] unavailable: ...` at start, `[DumpFile] device removed: ...` and
  `[DumpFile] written: <path> copy=<path> copied=1` on a removal. The Agility runtime rejects SM 6.9 shaders built with
  DXC 1.8 (preview hash), so the bundled DXC is 1.9.2609 (`Source/NativeTools/Compile/DXC/README.md`: touch the HLSL
  after a DXC change). Measured on this PC (RTX 4070 Ti): driver dump tier 0 on 617.42 (runtime data only, no GPU state),
  tier 2 on 621.47. Checks: `.claude/scenarios/dx-dump-file.py [--build] --launch [--config Debug]` (Agility on / D3D12 folder set
  aside, about 100 s) and `.claude/scenarios/dxc-bundled-sm69.py` (8 s).
  `gpu.hang confirm` (Debug builds, DX12 only; `Source/Renderer/RHI/RhiGpuHang.cpp`, `Shaders/Debug/GpuHang_CS.hlsl`)
  submits one compute thread that runs far past the TDR limit; `dx-dump-file.py --hang --config Debug` sends it and
  expects `[DumpFile] written:`. 2026-12-09 on this PC (NVIDIA driver 32.0.16.1742 = 617.42, Windows 26H2 build
  26300.9974): the TDR happens (Present returns DEVICE_REMOVED, reason DEVICE_HUNG; System log nvlddmkm id 153), but
  `GetDeviceErrorCode` returns 0, the begin callback never runs and no `.dxdmp` appears in `%LOCALAPPDATA%\CrashDumps`
  (also with the 1.620.2 d3dconfig's `dump-file-logging=true`: no `DXDumpFileLog.txt`). Suspected cause, unconfirmed:
  NVIDIA needs R620+ drivers for dump files (devblogs release post); retry after a driver update. Opening a dump in
  PIX: not checked yet. After a TDR the app keeps logging one `Present failed` line per frame until it is closed.
  2026-12-10 with driver 621.47 (32.0.16.2147): driver tier 2 (`driverOptionsMask=0x6F`), but PBRApp still gets no dump
  (same symptoms; `d3dconfig apps --add PBRApp.exe` + `dump-file-logging=true` writes no `DXDumpFileLog.txt` either).
  A standalone probe (one D3D12 device on the same Agility runtime, the same GpuHang_CS, factory + debug layer) narrowed
  it down: the dump is written (begin callback with errorCode 7, `.dxdmp` in CrashDumps) when no swap chain exists, when
  the swap chain sits on another DIRECT queue (idle or presenting), and for a COMPUTE-queue hang next to an idle swap
  chain; it is not written (errorCode 0, no callback) when the hang is on the swap chain's own queue (even with zero
  Present calls) or on a COMPUTE queue while another queue keeps presenting. Moving `gpu.hang` to the engine's compute
  queue did not help in PBRApp. One run per case, cause in the runtime / OS unknown. A hang from real render passes was
  not tried; going by the probe it likely gets no dump either, but still look for `[DumpFile]` lines after one.
  Known limit (user decision 2026-12-10): checking stopped here, so the app blob and the `Build\tmp\dxdump\` copy have
  never run end to end in an engine app. A probe dump is kept at `Build/keep/dxdump-probe/` for the PIX check (PIX is
  not installed on this PC, not opened yet). Once `gpu.hang` has submitted, it refuses further calls in the same run.
- Temporary outputs (2026-10-29, user: the repo kept filling up): agents write test recordings, screenshots and build logs
  to `Build/tmp/` only; anything worth keeping goes to `Build/keep/` (never cleaned). `Source/NativeTools/Debug/clean-temp.ps1 [-DryRun]
  [-Days 3] [-CacheDays 14] [-TmpDays N]` deletes entries older than Days in Build/tmp, the Build top level (except bin, obj,
  keep, PerfLab, shadercheck), loose png/log/err/bak/spv/mp4 next to the exes, bin Screenshots, untracked
  Source/NativeTools/Debug/Screenshots (golden.ps1 run outputs included; baselines live in Source/NativeTools/Debug/Golden), .sdag DAG caches unused
  for CacheDays and .smesh caches of temp-folder sources; git-tracked files are skipped. A Windows scheduled task
  "SasamiRenderer clean-temp" runs it daily at 04:00 (`-RegisterDaily [-At]` / `-Unregister`); runs are logged to
  Build/keep/clean-temp.log. First run: 11.54 GB freed.
- GPU frame capture with RenderDoc (2026-12-03, task 20261203-renderdoc-capture): `Source/NativeTools/Debug/fetch-renderdoc.ps1`
  puts the portable RenderDoc 1.47 (SHA256-checked zip, no installer) in `Build/keep/tools/RenderDoc_1.47_64`. `run-wsl.ps1 -RenderDoc`
  sets `SASAMI_RENDERDOC=<renderdoc.dll>`, which `ApplicationCore::Run` loads before any D3D call (`[RenderDoc] loaded (API x.y.z)`
  in exe.log). `debug.gpucapture <pathTemplate>` captures the next presented frame to `<pathTemplate>_frame<N>.rdc`;
  `debug.gpucapture status` returns `loaded= captures= last=` (poll until captures grows). Open the .rdc with `qrenderdoc.exe`
  from the same folder; `renderdoccmd thumb --out <png> <rdc>` checks a file is readable. The RenderDoc overlay is masked off.
  Under RenderDoc, Work Graphs are reported unsupported (vgraster falls back to compute). Vulkan captures also need
  `renderdoccmd vulkanlayer --register --user` (writes HKCU, not done by the script; not checked). DX11 / OpenGL not checked.
  Check: `.claude/scenarios/renderdoc-gpucapture.py` (PBRApp Release, about 56 s).
- Nsight Graphics GPU Trace from the CLI (2026-12-05, task 20260830-todo115): `Source/NativeTools/Debug/nsight-gputrace.ps1
  -App <App> [-Configuration Release] [-StartAfterMs 20000] [-Frames 1] [-MetricSet "Throughput Metrics"] [-MultiPassMetrics]`
  launches the app under `ngfx.exe --activity "GPU Trace Profiler" --auto-export` (newest Nsight Graphics in Program Files,
  2026.3.0 here) with SASAMI_DEBUG_REMOTE=1, so pipe.ps1 can set the scene up during the wait. Output in
  `Build/tmp/nsight/<App>_<time>/` (ngfx.log + trace). Do not pass `--platform` to ngfx: Qt takes it as `-platform` and ngfx
  never starts (a hidden error, the call hangs). GPU Trace needs the GPU performance counters: on this PC they are admin-only
  (`RmProfilingAdminOnly` unset, sessions not elevated), ngfx logs "GPU Performance Counters unavailable" and the script exits 2.
  Allow them once for all users (NVIDIA Control Panel > Developer > Manage GPU Performance Counters, or
  `HKLM\SYSTEM\CurrentControlSet\Services\nvlddmkm\Global\NVTweak` DWORD `RmProfilingAdminOnly=0`, then reboot).
  Not yet seen working: the trace file extension (`.ngfx-gputrace` assumed) and the auto-export file layout.
  Check: `.claude/scenarios/nsight-gputrace.py` (PBRApp Release).

## Sasami.Common module (SasamiCommon.lib)
- 2026-12-04, task 20260829-todo143: Source/Common Math / Jobs / Tools / Profiling / Boot are the named module
  `Sasami.Common`, built by `SasamiCommon.vcxproj` (static lib, no PCH). `Source/Common/Sasami.Common.ixx` is the only
  interface: it reads the 23 headers inside `export { }`; the .cpp files are implementation units (`module Sasami.Common;`).
  Each header stops with `#error` unless SASAMI_COMMON_MODULE_INTERFACE is defined, so other layers write
  `import Sasami.Common;` and cannot `#include` them. Namespaces are unchanged (`SasamiEngine::Common::*`, plus the
  `namespace SasamiEngine { using namespace Common::...; }` lines, which reach importers).
- Wiring: the .ixx writes `Build/bin/<platform>/<config>/<rhi>/Modules/Sasami.Common.ifc` (`SasamiCommonModuleFile`
  in SasamiBuild.props); every other project gets it through `AdditionalModuleDependencies` (`/reference`).
  SasamiRenderer and AppFramework have a ProjectReference to SasamiCommon (LinkLibraryDependencies false like the
  Renderer one); the apps link it transitively.
- MSVC breaks (C2011 / C2572 redefinitions in the STL) when a source #includes an STL header after the import and the
  module already read it. `Source/Common/SasamiCommonStd.h` lists the module's global-module-fragment headers and
  StdFirst.h (force-included everywhere, also through SasamiPch.h) reads it first. A Common header that needs a new
  system header adds it there, not in the header itself.
- Forward-declaring a Common type outside the module (`namespace SasamiEngine::Common::JobSystem { class JobCounter; }`)
  is error C7756; import the module instead.
- Macros cannot be exported; Common headers define none today. Keep it that way.
- Check: `.claude/scenarios/sasami-common-module.py [--build]` (guards, no includes left, layer probes with cl:
  an exported name compiles, a header include and a GMF-only name are rejected).

## Android build (`android/`, task 20260904-todo104)
- 2026-12-10: Gradle + CMake project in `android/` (NativeActivity, `lib_name=sasami`, Vulkan 1.1 required,
  arm64-v8a and x86_64, minSdk 28). Gradle runs the repo root `CMakeLists.txt` with `-DSASAMI_RHI=VULKAN`; under
  `ANDROID` it builds SasamiCommon and `android/app/src/main/cpp` (`libsasami.so`, `AndroidMain.cpp` logs to logcat tag
  `Sasami` and runs the view-projection selftest) and stops before Renderer / AppFramework / PBRApp.
- Tools (installed 2026-12-10): Android Studio 2026.2.3.6 (winget), SDK `%LOCALAPPDATA%\Android\Sdk` with NDK
  29.0.14206865 (clang 21), cmake 4.1.2, platforms;android-36, build-tools 36.1.0; Gradle 9.9.3 wrapper, AGP 9.5.3,
  JDK = Android Studio's `jbr`.
- Build: `Source/NativeTools/Compile/Build/build-android.ps1 [-Task assembleDebug]` (log `Build/tmp/android_<Task>.log`,
  APK `android/app/build/outputs/apk/debug/app-debug.apk`). Check: `.claude/scenarios/android-build.py [--windows]`.
- clang notes: the module's global module fragment is not visible to implementation units, so each Common .cpp includes
  the STL headers it uses; libc++ has no `__cpp_lib_construct_at`, so StdFirst.h skips its fallback under `_LIBCPP_VERSION`.
  `SASAMI_FORCE_STD_FIRST` (SasamiBuild.cmake) is `/FI` on MSVC and `-include` elsewhere. SasamiPch.h includes the
  Windows SDK / D3D12 only under `_WIN32`.
- Vulkan backend: `IRHIDevice::Initialize` takes `NativeWindowHandle` (HWND on Windows, `ANativeWindow*` with
  PLATFORM_ANDROID); `VulkanGraphicsDeviceSetup.cpp` uses VK_KHR_android_surface on `__ANDROID__`. Not compiled for
  Android yet.
- Open: the RHI interface (`Renderer/RHI/GraphicsDevice.h`) itself uses D3D12 types (ID3D12*, D3D12_*, HRESULT), so the
  Renderer cannot be built for Android by excluding DX12-only files alone (todo104 step 4). Not run on a device or emulator.

## Shader compiler (`Source/NativeTools/Compile/Shader`)
- 2026-12-07, task 20261201-nativetools-shader-compiler-unify: `ShaderCompiler.{h,cpp}`
  (`SasamiEngine::NativeTools::Compile::ShaderCompiler`) is the one place for the shader root, the .cso path rule
  (`<exe>/Shaders/<rel dir>/<stem>.<entry>.<target>.cso`, `lib` as entry for lib_6_x), the .cso staleness check
  (follows quoted #includes), the dxcompiler.dll load and the DXC call. `ShaderBlobCache` moved here too (alias left
  in `Renderer::Resources`). Built into SasamiRenderer.lib; no separate project.
- `Renderer/Resources/ShaderCompilationService.h` keeps only the device-dependent shader model clamp
  (`ResolveEffective*`, needs ID3D12Device) and re-exports the compiler names with using-declarations, so the ~60
  includers still write `ShaderCompilationService::X`. The old `AdHocShaderCompileUtility` and the copies in
  `DxrRayTracerUtility` (project root, DXC dll load) are gone.
- Arguments are unchanged per path: `CompileShader` (PSO cache) passes `-E -T -I <Shaders> -WX` (+ SPIR-V shifts
  for Vulkan) + `-Zi -Od` / `-O3`; `GetOrCompileShaderBytecodeDxc` (SWRT / GI / Fluid / Particles / DXR lib) adds
  `-HV 2021` and drops `-E` for an empty entry. What changed: the ad-hoc and DXR paths now load the same
  dxcompiler.dll as the PSO path (DXC_DLL, DXC_EXECUTABLE's folder, bundled Compile/DXC, exe folder, system), and
  ad-hoc compile errors go to DebugLog instead of OutputDebugStringA only. A candidate dll that loads but has no
  `DxcCreateInstance` export is freed and the next candidate is tried (before, the search stopped at it).
- Vulkan raster pipelines (sky, shadow, skinned, native mesh, AO) call `CompileShader(..., spirv = true)` on every
  launch; SPIR-V is not cached on disk, so there is no .spv to see rewritten.
- Not through it, on purpose: DX11 (`Dx11ConversionUtils.h`, `Dx11ShaderInclude.h`) compiles with FXC
  (`D3DCompileFromFile`, SM5 DXBC), which DXC cannot emit. The Vulkan RT smoke test
  (`VulkanGraphicsDeviceRayTracing.cpp`) uses the shared dll load but keeps its own arguments
  (`lib_6_6 -spirv -fspv-target-env=vulkan1.2 -HV 2021`, no register shifts) and does not cache to disk.
- Not yet checked at runtime (task verify): .cso rewrite after touching an HLSL on DX12 and the DXR library,
  Vulkan / DX11 drawing with no DXC failure in the log. Static check: `.claude/scenarios/shader-compiler-single-source.py`;
  runtime check: `.claude/scenarios/nativetools-compile-dxc-recompile.py`.

## RHI compute on every backend (`Source/Renderer/RHI/RhiComputeShaderSource.h`)
- 2026-12-09, task 20261202-fluid-v2-particle-volumetric stage 1. Only inline root descriptors
  (`SetCompute*View` with a GPU address) are DX12-only. Descriptor tables (`AllocateRhiDescriptors` +
  `CreateRhiBuffer{ShaderResource,UnorderedAccess}View` + `SetComputeDescriptorTable`) exist on all four backends,
  so a compute job written against them can run everywhere. What was missing, and what was added:
  - Shader format per backend: `LoadRhiComputeShader(api, relPath, entry, code, error)` returns DXIL cs_6_0 (DX12,
    cached .cso), SPIR-V cs_6_0 (Vulkan, not cached), DXBC cs_5_0 through FXC (DX11) or the GLSL 430 text in
    `<hlsl dir>/Generated/<stem>.<entry>.glsl` (OpenGL).
  - DX11 and OpenGL bound a descriptor-table slot at the register equal to the slot number. They now look up the
    layout's `baseRegister` for the slot (Vulkan already did, through `ToVkBindingNumber`). Without a layout entry
    the slot is still used. Every earlier caller of `SetComputeDescriptorTable` refuses non-DX12 backends, so no
    existing path changed behaviour.
  - OpenGL had no barrier between a compute write and a copy / `glGetBufferSubData`: `TransitionResources` now
    issues `glMemoryBarrier(GL_ALL_BARRIER_BITS)` when a resource leaves `UnorderedAccess`.
- OpenGL GLSL is generated ahead of time and committed: list the kernel in `Shaders/Compute/GlslKernels.txt` and run
  `python -I Source/NativeTools/Compile/ShaderGen/compute_glsl_gen.py` (DXC `-spirv`, then the Vulkan SDK's
  spirv-cross `--version 430`; needs `VULKAN_SDK`). `--check` exits 1 when a committed file is stale.
- Rules for kernels: SRV tN binds at GL SSBO binding N and buffer UAV uN at 16 + N (`GLSL_UAV_BINDING_OFFSET`),
  so SRVs stay below t16 (the generator stops on a binding used twice).
  Parameters go in a StructuredBuffer SRV, not a cbuffer (Vulkan buffer SRVs are storage-buffer descriptors).
  Structured elements use 4-byte scalars, uint4 or float4 only (float3 arrays lay out differently in GL std430).
- Check: `rhi.compute selftest` (any app; `Shaders/Compute/RhiComputeSelfTest_CS.hlsl` reuses t0/t1 and u0/u1 so
  slot-number binding fails) and `.claude/scenarios/rhi-compute-backends.py [--build]` for Release, the three
  backend configs and Debug (debug-layer severity 0/1 count).
- Known limits: OpenGL texture UAVs (RWTexture) do not work in generated kernels yet: the generator shifts every u
  register by 16, while the backend binds a texture UAV at image unit N. DX11 at feature level 11.0 has 8 CS UAV slots. Pipelines and layouts cannot be destroyed
  through the RHI, so jobs keep them per device; a pipeline that fails after its layout was created leaks the layout
  on each retry. GL 4.3 only guarantees 8 SSBO bindings (`GL_MAX_SHADER_STORAGE_BUFFER_BINDINGS`), so u0 at binding
  16 needs a driver that exposes more (checked on this machine's driver only; untested on others).

## MCP servers (`.mcp.json`)
- `nvidia-cuda-docs`: NVIDIA's hosted CUDA MCP Server (part of Nsight AI, https://developer.nvidia.com/nsight-ai).
  CUDA documentation and code-sample search for coding help; it does not profile. Claude Code asks to approve
  project servers on first use; sign in with an NVIDIA Developer account from `/mcp` the first time. Codex needs
  its own `codex mcp add nvidia-cuda-docs --url <same URL>`. Check: `python .claude/scenarios/mcp-config-cuda-docs.py`.

## Models split into parts (no Git LFS)
- GitHub rejects files over 100 MB and the repo no longer uses LFS, so a larger model is stored as
  `X.part00.fbx`, `X.part01.fbx`, ... next to where `X.fbx` would be. Callers keep the path `X.fbx`:
  `ResolveModelSourceFiles` (`Source/Application/Loader/SplitModelParts.h`) returns the whole file if it exists,
  else the parts in order; the FBX loader appends the meshes of each part, the `.smesh` cache stamps the parts'
  total size and newest write time, and the editor's content list shows one `X.fbx` entry.
- Split with `python3 Source/NativeTools/Assets/split_fbx.py <in.fbx> --parts 3 [--out-dir DIR]`. Node property
  bytes (compressed arrays included) are copied verbatim; geometries are cut into contiguous runs in file order,
  and each part carries its models' ancestors, materials / textures and animation nodes. It verifies itself
  (object union, geometry order, size limit) and `--verify <parts...>` re-runs that check.
- BistroExterior.fbx (114.3 MB) became three parts of 39-41 MB on 2026-12-05. Identity check:
  `python.exe -I .claude/scenarios/bistro-split-identity.py --parts-dir <dir> --whole <original> [--config Debug]`
  compares the `.smesh` bytes, the loader's submesh / vertex / triangle counts and three fixed views
  (Release: identical .smesh, changedPx=0 in every view). The original is kept in `Build/keep/`.
