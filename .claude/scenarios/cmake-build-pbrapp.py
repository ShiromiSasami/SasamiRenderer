r"""CMake build of PBRApp (task 20260802-todo203, stages 1-3).

Checks:
  1. build-cmake.ps1 -Preset <preset> -Target PBRApp exits 0 and its log has no compiler / linker / CMake error.
  2. Build/cmake/<preset>/ has SasamiCommon.lib, SasamiRenderer.lib, SasamiAppFramework.lib, bin/PBRApp.exe,
     at least 51 prebuilt .cso under bin/Shaders, dxcompiler.dll / dxil.dll and the Agility runtime in bin/D3D12/.
  3. The CMake PBRApp.exe starts headless through run-wsl.ps1 -CMakePreset, answers render.passes on the debug pipe,
     closes with an [Exit] line, and (DX12 presets only) this run's exe.log says "[Agility] D3D12 SDK ... from
     <this tree>\bin\D3D12\" with no OS-runtime fallback line.

Run:   python -I .claude/scenarios/cmake-build-pbrapp.py [--preset release] [--no-launch]
       (from the repo root; the first build takes ~3 min, an up-to-date one a few seconds)
Expect: one OK line per check, PASS, exit code 0. PBRApp from Build/cmake/<preset> must not already run.
"""
import argparse
import glob
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

PRESETS = ("debug", "release", "release-dx11", "release-vulkan", "release-opengl")   # CMakePresets.json
DX12_PRESETS = ("debug", "release")   # the [Agility] line is checked only for these


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--preset", default="release", choices=PRESETS)
    ap.add_argument("--no-launch", action="store_true")
    args = ap.parse_args()
    rep = lib.Reporter()
    config = lib.CMAKE_CONFIG_PREFIX + args.preset

    r, errors, _ = lib.build_cmake(args.preset, "PBRApp")
    summary = [l for l in r.stdout.splitlines() if l.startswith("[build-cmake]")]
    print("-- " + (summary[-1] if summary else (r.stdout + r.stderr).strip()[-300:]))
    rep.report("build-cmake.ps1 PBRApp exit 0", r.returncode == 0, f"exit={r.returncode}")
    rep.report("build log has no error lines", not errors, "; ".join(errors[:5]))

    tree = os.path.join(lib.REPO, "Build", "cmake", args.preset)
    bin_dir = lib.exe_dir(config)
    for rel in ("lib/SasamiCommon.lib", "lib/SasamiRenderer.lib", "lib/SasamiAppFramework.lib",
                "bin/PBRApp.exe", "bin/dxcompiler.dll", "bin/dxil.dll", "bin/D3D12/D3D12Core.dll"):
        path = os.path.join(tree, rel)
        rep.report(f"{rel} exists", os.path.isfile(path), path)
    cso = glob.glob(os.path.join(bin_dir, "Shaders", "**", "*.cso"), recursive=True)
    rep.report("prebuilt shaders >= 51 .cso", len(cso) >= 51, f"count={len(cso)}")

    if args.no_launch or not rep.ok:
        return rep.finish()

    def body(pipe, rep):
        lib.check(pipe, rep, "render.passes", "OK", lambda s: s.startswith("OK"))

    applog = lib.exe_log_path("PBRApp", config)
    start = time.time()
    lib.launch_checked(rep, "PBRApp", config, "app.ui hide", body, 180, "cmake")
    if args.preset not in DX12_PRESETS:
        return rep.finish()
    # Only this run's log; the device must come from the bin/D3D12 runtime without the OS-runtime retry.
    fresh = os.path.isfile(applog) and os.path.getmtime(applog) >= start - 1.0
    text = lib.log_since(applog, 0) if fresh else ""
    agility = [l.strip() for l in text.splitlines() if "[Agility]" in l]
    print("-- " + (" | ".join(agility) if agility else "no [Agility] line in this run's log"))
    want = os.path.normcase(os.path.join(bin_dir, "D3D12"))
    loaded = any(l.startswith("[Agility] D3D12 SDK") and os.path.normcase(l).rstrip("\\/").endswith(want) for l in agility)
    retried = any("retrying with the OS" in l or "not used" in l for l in agility)
    rep.report("exe.log: Agility SDK loaded from this tree's bin/D3D12, no OS-runtime fallback",
               loaded and not retried, f"log={applog} fresh={fresh}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
