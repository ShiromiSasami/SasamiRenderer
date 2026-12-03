"""Scenario for task verify-improve-vulkan-validation-launch.

Checks without launching anything:
  1. run-wsl.ps1 -PrintCommand -VulkanValidation puts the four VK_* variables and the log path into cmd.exe.
  2. Without -VulkanValidation no VK_* variable is set.
  3. vvl-summary.ps1 counts a synthetic log per severity and VUID.
With --launch (needs Build/bin/x64/Release/Vulkan/CrowdApp.exe and the Vulkan SDK layer):
  4. Starts CrowdApp Release_Vulkan headless with -VulkanValidation, waits, closes it with
     Source/NativeTools/Debug/close-app.ps1 (WM_CLOSE to the hidden window, so the layer flushes its file; taskkill
     without /F refuses a hidden window), checks no process is left and the log file exists
     (run-wsl.ps1 deletes it before the start, so only the layer can have created it); a non-empty
     log must also give a summary with total=. Since 2026-11-24 CrowdApp writes no message, so this
     no longer proves that messages reach the file; the exe.log line "[Vulkan] instance layers:" must
     name VK_LAYER_KHRONOS_validation with validationDll=1 instead.
  5. Starts CrowdApp again without -VulkanValidation: the line must read "layers: none" with validationDll=0.
Exit code 0 when every step is OK.
"""
import argparse
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

rep = lib.Reporter()
report = rep.report


def run_wsl(extra_args, headless=True):
    r = lib.run_wsl("CrowdApp", "Release_Vulkan", extra_args=extra_args, headless=headless, timeout=60)
    return r.returncode, r.stdout, r.stderr


def check_print_command(tmp):
    log = os.path.join(tmp, "dir with space", "vvl.txt")
    code, out, err = run_wsl(["-VulkanValidation", "-ValidationLog", log, "-PrintCommand"])
    report("print command exit code", code == 0, f"code={code} err={err.strip()}")
    expected = [
        "set VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation&&",
        f'set "VK_KHRONOS_VALIDATION_LOG_FILENAME={os.path.abspath(log)}"&&',
        "set VK_KHRONOS_VALIDATION_DEBUG_ACTION=VK_DBG_LAYER_ACTION_LOG_MSG&&",
        "set VK_KHRONOS_VALIDATION_REPORT_FLAGS=error,warn&&",
        "set SASAMI_HEADLESS=1&&",
        r"Build\bin\x64\Release\Vulkan\CrowdApp.exe",
    ]
    for e in expected:
        report(f"command contains {e}", e.lower() in out.lower(), f"actual={out.strip()}")
    report("print command does not create the log dir", not os.path.exists(os.path.dirname(log)))

    code, out, _ = run_wsl(["-PrintCommand"], headless=False)
    report("no VK_ variables without -VulkanValidation", code == 0 and "VK_" not in out, f"actual={out.strip()}")


def check_summary(tmp):
    log = os.path.join(tmp, "vvl_sample.txt")
    with open(log, "w", encoding="utf-8") as f:
        f.write(
            "Validation Error: [ VUID-A-01 ] | MessageID = 0x1\nbody\nObjects: 1\n\n"
            "Validation Error: [ VUID-A-01 ] | MessageID = 0x1\nbody\n\n"
            "Validation Warning: [ BestPractices-X ] | MessageID = 0x2\nbody\n\n"
            "Validation Error: [ VUID-B-02 ] Object 0: handle = 0x3 | MessageID = 0x3 | old one-line format\n"
            "The Vulkan spec states: ... (https://example/#VUID-A-01)\n"
        )
    s = lib.vvl_summary(log)
    code, out, err = s.returncode, s.stdout, s.stderr
    lines = [l.strip() for l in out.strip().splitlines()]
    expected = ["2 Error VUID-A-01", "1 Error VUID-B-02", "1 Warning BestPractices-X", "total=4 ids=3"]
    report("summary counts per VUID", code == 0 and lines == expected, f"expected={expected} actual={lines} err={err.strip()}")


def check_layer_line(tag, applog, start, validation):
    """VulkanGraphicsDeviceSetup.cpp writes "[Vulkan] instance layers: <names|none> ... validationDll=0|1
    messenger=0" after vkCreateInstance; it tells a layer that loaded and stayed silent from one that never
    loaded, which an empty validation log cannot."""
    fresh = os.path.exists(applog) and os.path.getmtime(applog) >= start
    report(f"{tag}: app log written by this run", fresh, applog)
    if fresh:
        lib.check_vulkan_layers(rep, tag, applog, validation)


def check_launch(tmp, validation=True):
    tag = "launch" if validation else "launch without validation"
    exe = lib.exe_path("CrowdApp", "Release_Vulkan")
    if not os.path.exists(exe):
        report(f"{tag}: CrowdApp Release_Vulkan exe exists", False, exe)
        return
    log = os.path.join(lib.REPO, "Build", "tmp", "vvl", "scenario_crowd.txt")
    if validation and os.path.exists(log):
        os.remove(log)  # run-wsl.ps1 deletes it too; kept so the check does not depend on that
    start = time.time()
    code, out, err = run_wsl(["-VulkanValidation", "-ValidationLog", log] if validation else [])
    report(f"{tag}: run-wsl.ps1", code == 0 and (not validation or "validation log:" in out),
           f"out={out.strip()} err={err.strip()}")
    time.sleep(20)
    pids = lib.exe_pids(exe)
    report(f"{tag}: app is running", len(pids) > 0, " ".join(pids))
    lib.close_exe_checked(rep, tag, exe)
    check_layer_line(tag, exe + ".log", start, validation)
    if not validation:
        return
    size = os.path.getsize(log) if os.path.exists(log) else -1
    # Since 2026-11-24 CrowdApp reports no VUID, so a 0-byte log is the normal result.
    report("launch: validation log written", size >= 0, f"path={log} size={size}")
    if size == 0:
        print(f"-- validation log is empty ({log})")
    if size > 0:
        s = lib.vvl_summary(log)
        code, out, err = s.returncode, s.stdout, s.stderr
        print(f"-- validation summary exit={code}:")
        print(out.strip())
        if err.strip():
            print(f"-- vvl-summary stderr: {err.strip()}")
        report("launch: validation summary has total=", code == 0 and "total=" in out, f"exit={code}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--launch", action="store_true", help="also start CrowdApp Release_Vulkan with the layer")
    args = ap.parse_args()
    tmp = tempfile.mkdtemp(prefix="vvl_scenario_")
    try:
        check_print_command(tmp)
        check_summary(tmp)
        if args.launch:
            check_launch(tmp)
            check_launch(tmp, validation=False)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
