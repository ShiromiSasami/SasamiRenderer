"""Scenario for task 20261122-vulkan-white-dummy-helper-placement.

Checks without launching anything (code reading):
  1. The old mesh-only name CreateNativeMeshWhiteDummyImage is gone from Source/.
  2. CreateUploadedImage and CreateWhiteDummyImage are defined in VulkanGraphicsDeviceResource.cpp,
     and UploadRhiTextureLayers calls CreateUploadedImage.
  3. The native mesh defaults (2D + ambient cube) and the sky dummy cube call CreateWhiteDummyImage.
  4. WriteNativeSkyCubeSet is defined once and called from both the dummy set and the environment set.
With --launch (needs the Release_Vulkan exes; build them first with build-app.ps1):
  5. Starts CrowdApp (sky dummy cube path, no environment) and PBRApp (environment cube) headless with
     -VulkanValidation, waits, closes them with Source/NativeTools/Debug/close-app.ps1 (WM_CLOSE to the hidden window;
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
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

REPO = lib.REPO
VK = os.path.join(REPO, "Source", "Renderer", "Backends", "Vulkan")
rep = lib.Reporter()
report = rep.report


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


def launch(app):
    exe = lib.exe_path(app, "Release_Vulkan")
    if not os.path.exists(exe):
        report(f"{app}: Release_Vulkan exe exists", False, exe)
        return
    vlog = os.path.join(REPO, "Build", "tmp", "vvl", f"scenario_white_dummy_{app}.txt")
    if os.path.exists(vlog):
        os.remove(vlog)  # run-wsl.ps1 deletes it too; kept so the check does not depend on that
    applog = exe + ".log"
    start = time.time()
    r = lib.run_wsl(app, "Release_Vulkan", extra_args=["-VulkanValidation", "-ValidationLog", vlog], timeout=60)
    report(f"{app}: run-wsl.ps1", r.returncode == 0, f"out={r.stdout.strip()} err={r.stderr.strip()}")
    time.sleep(20)
    pids = lib.exe_pids(exe)
    report(f"{app}: app is running after 20 s", len(pids) > 0, " ".join(pids))
    lib.close_exe_checked(rep, app, exe)
    fresh = os.path.exists(applog) and os.path.getmtime(applog) >= start
    report(f"{app}: app log written by this run", fresh, applog)
    if fresh:
        with open(applog, encoding="utf-8", errors="replace") as f:
            bad = [l.strip() for l in f if "upload failed" in l or "staging buffer failed" in l]
        report(f"{app}: no upload failure lines", not bad, "; ".join(bad[:5]))
        lib.check_vulkan_layers(rep, app, applog)
    # Since 2026-11-24 PBRApp/CrowdApp report no VUID, so an empty log is the normal result.
    report(f"{app}: validation log written", os.path.exists(vlog), vlog)
    if os.path.exists(vlog) and os.path.getsize(vlog) > 0:
        r = lib.vvl_summary(vlog)
        print(f"-- {app} validation summary ({vlog}), exit={r.returncode}:")
        print(r.stdout.strip())
        if r.stderr.strip():
            print(f"-- {app} vvl-summary stderr: {r.stderr.strip()}")
        report(f"{app}: validation summary has total=", r.returncode == 0 and "total=" in r.stdout,
               f"exit={r.returncode}")
    elif os.path.exists(vlog):
        print(f"-- {app} validation log is empty ({vlog})")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--launch", action="store_true", help="also start CrowdApp and PBRApp Release_Vulkan")
    args = ap.parse_args()
    check_code()
    if args.launch:
        launch("CrowdApp")
        launch("PBRApp")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
