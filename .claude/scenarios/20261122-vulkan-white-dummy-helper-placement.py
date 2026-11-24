"""Scenario for task 20261122-vulkan-white-dummy-helper-placement.

Checks without launching anything (code reading):
  1. The old mesh-only name CreateNativeMeshWhiteDummyImage is gone from Source/.
  2. CreateUploadedImage and CreateWhiteDummyImage are defined in VulkanGraphicsDeviceResource.cpp,
     and UploadRhiTextureLayers calls CreateUploadedImage.
  3. The native mesh defaults (2D + ambient cube) and the sky dummy cube call CreateWhiteDummyImage.
  4. WriteNativeSkyCubeSet is defined once and called from both the dummy set and the environment set.
With --launch (needs the Release_Vulkan exes; build them first with build-app.ps1):
  5. Starts CrowdApp (sky dummy cube path, no environment) and PBRApp (environment cube) headless with
     -VulkanValidation, waits, closes them with Tools/Debug/close-app.ps1 (WM_CLOSE to the hidden window;
     taskkill without /F refuses windowless-looking processes), checks they exited through WM_CLOSE and
     left no process, and that the app log has no "upload failed" / "staging buffer failed" line.
     The validation log file must exist (run-wsl.ps1 deletes it before the start); when it is not
     empty the summary must print total= (VUIDs are not judged here). The exe.log line
     "[Vulkan] instance layers:" must name VK_LAYER_KHRONOS_validation with validationDll=1, since an
     empty validation log alone cannot tell a silent layer from one that never loaded.
Exit code 0 when every step is OK.
"""
import argparse
import os
import re
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
VK = os.path.join(REPO, "Source", "Renderer", "Backends", "Vulkan")
RUN_WSL = os.path.join(REPO, "Tools", "Debug", "run-wsl.ps1")
SUMMARY = os.path.join(REPO, "Tools", "Debug", "vvl-summary.ps1")
CLOSE_APP = os.path.join(REPO, "Tools", "Debug", "close-app.ps1")
failures = 0


def report(name, ok, detail=""):
    global failures
    if not ok:
        failures += 1
    print(f"{'OK' if ok else 'NG'} {name}{(' : ' + detail) if detail and not ok else ''}")


def read(name):
    with open(os.path.join(VK, name), encoding="utf-8", errors="replace") as f:
        return f.read()


def check_code():
    hits = []
    for root, _, files in os.walk(os.path.join(REPO, "Source")):
        for fn in files:
            if fn.endswith((".cpp", ".h")):
                p = os.path.join(root, fn)
                with open(p, encoding="utf-8", errors="replace") as f:
                    if "CreateNativeMeshWhiteDummyImage" in f.read():
                        hits.append(os.path.relpath(p, REPO))
    report("old name CreateNativeMeshWhiteDummyImage is gone", not hits, f"found in {hits}")

    res = read("VulkanGraphicsDeviceResource.cpp")
    report("CreateUploadedImage defined in Resource.cpp",
           "VulkanGraphicsDevice::CreateUploadedImage(" in res)
    report("CreateWhiteDummyImage defined in Resource.cpp",
           "VulkanGraphicsDevice::CreateWhiteDummyImage(" in res)
    m = re.search(r"VulkanGraphicsDevice::UploadRhiTextureLayers\((.*?)\n    }\n", res, re.S)
    report("UploadRhiTextureLayers calls CreateUploadedImage",
           m is not None and "CreateUploadedImage(" in m.group(1),
           "body not found" if m is None else "call not found")

    mesh = read("VulkanGraphicsDeviceNativeMeshDefaultTextures.cpp")
    n = len(re.findall(r"if \(!CreateWhiteDummyImage\(", mesh))
    report("native mesh defaults call CreateWhiteDummyImage twice (2D + ambient cube)", n == 2, f"calls={n}")

    sky = read("VulkanGraphicsDeviceSky.cpp")
    report("sky dummy cube calls CreateWhiteDummyImage", "CreateWhiteDummyImage(" in sky)
    defs = len(re.findall(r"void VulkanGraphicsDevice::WriteNativeSkyCubeSet\(", sky))
    calls = len(re.findall(r"^\s+WriteNativeSkyCubeSet\(", sky, re.M))
    report("WriteNativeSkyCubeSet defined once", defs == 1, f"defs={defs}")
    report("WriteNativeSkyCubeSet called from dummy and environment sets", calls == 2, f"calls={calls}")


def check_layer_line(app, applog):
    """An empty validation log proves nothing unless the layer loaded: VulkanGraphicsDeviceSetup.cpp writes
    "[Vulkan] instance layers: <names|none>[ missing=...] validationDll=0|1 messenger=0" after vkCreateInstance."""
    with open(applog, encoding="utf-8", errors="replace") as f:
        lines = [l.strip() for l in f if "[Vulkan] instance layers:" in l]
    line = lines[-1] if lines else ""
    print(f"-- {app} {line or 'no [Vulkan] instance layers line'}")
    # The name must be in the found list right after "layers:", not only after missing=.
    report(f"{app}: validation layer loaded (instance layers line)",
           "instance layers: VK_LAYER_KHRONOS_validation" in line and "validationDll=1" in line,
           line or "line missing")


def launch(app):
    exe = os.path.join(REPO, "Build", "bin", "x64", "Release", "Vulkan", f"{app}.exe")
    if not os.path.exists(exe):
        report(f"{app}: Release_Vulkan exe exists", False, exe)
        return
    vlog = os.path.join(REPO, "Build", "tmp", "vvl", f"scenario_white_dummy_{app}.txt")
    if os.path.exists(vlog):
        os.remove(vlog)  # run-wsl.ps1 deletes it too; kept so the check does not depend on that
    applog = exe + ".log"
    start = time.time()
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", RUN_WSL,
                        "-App", app, "-Configuration", "Release_Vulkan", "-Headless",
                        "-VulkanValidation", "-ValidationLog", vlog],
                       capture_output=True, text=True, timeout=60)
    report(f"{app}: run-wsl.ps1", r.returncode == 0, f"out={r.stdout.strip()} err={r.stderr.strip()}")
    time.sleep(20)
    q = subprocess.run(["powershell.exe", "-NoProfile", "-Command",
                        "(Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -eq '%s' }).ProcessId" % exe],
                       capture_output=True, text=True)
    pids = [p for p in q.stdout.split() if p.isdigit()]
    report(f"{app}: app is running after 20 s", len(pids) > 0, q.stdout.strip())
    close_app(app, exe, pids)
    fresh = os.path.exists(applog) and os.path.getmtime(applog) >= start
    report(f"{app}: app log written by this run", fresh, applog)
    if fresh:
        with open(applog, encoding="utf-8", errors="replace") as f:
            bad = [l.strip() for l in f if "upload failed" in l or "staging buffer failed" in l]
        report(f"{app}: no upload failure lines", not bad, "; ".join(bad[:5]))
        check_layer_line(app, applog)
    # Since 2026-11-24 PBRApp/CrowdApp report no VUID, so an empty log is the normal result.
    report(f"{app}: validation log written", os.path.exists(vlog), vlog)
    if os.path.exists(vlog) and os.path.getsize(vlog) > 0:
        r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", SUMMARY,
                            "-Path", vlog], capture_output=True, text=True)
        print(f"-- {app} validation summary ({vlog}), exit={r.returncode}:")
        print(r.stdout.strip())
        if r.stderr.strip():
            print(f"-- {app} vvl-summary stderr: {r.stderr.strip()}")
        report(f"{app}: validation summary has total=", r.returncode == 0 and "total=" in r.stdout,
               f"exit={r.returncode}")
    elif os.path.exists(vlog):
        print(f"-- {app} validation log is empty ({vlog})")


def close_app(app, exe, pids):
    """Closes the app through WM_CLOSE (close-app.ps1), Stop-Process as a fallback, and reports how."""
    args = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", CLOSE_APP,
            "-ExePath", exe, "-TimeoutSec", "30"]
    r = subprocess.run(args, capture_output=True, text=True, timeout=90)
    for line in r.stdout.strip().splitlines():
        print(f"-- {app} {line.strip()}")
    if r.stderr.strip():
        print(f"-- {app} close-app.ps1 stderr: {r.stderr.strip()}")
    report(f"{app}: closed through WM_CLOSE (not forced)", r.returncode == 0 and "method=wm_close" in r.stdout,
           f"exit={r.returncode} pids={pids}")
    q = subprocess.run(["powershell.exe", "-NoProfile", "-Command",
                        "(Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -eq '%s' }).ProcessId" % exe],
                       capture_output=True, text=True)
    left = [p for p in q.stdout.split() if p.isdigit()]
    report(f"{app}: no process left", not left, f"left={left}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--launch", action="store_true", help="also start CrowdApp and PBRApp Release_Vulkan")
    args = ap.parse_args()
    check_code()
    if args.launch:
        launch("CrowdApp")
        launch("PBRApp")
    print("PASS" if failures == 0 else f"FAIL ({failures})")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
