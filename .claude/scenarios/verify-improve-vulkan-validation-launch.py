"""Scenario for task verify-improve-vulkan-validation-launch.

Checks without launching anything:
  1. run-wsl.ps1 -PrintCommand -VulkanValidation puts the four VK_* variables and the log path into cmd.exe.
  2. Without -VulkanValidation no VK_* variable is set.
  3. vvl-summary.ps1 counts a synthetic log per severity and VUID.
With --launch (needs Build/bin/x64/Release/Vulkan/CrowdApp.exe and the Vulkan SDK layer):
  4. Starts CrowdApp Release_Vulkan headless with -VulkanValidation, waits, closes it with
     Tools/Debug/close-app.ps1 (WM_CLOSE to the hidden window, so the layer flushes its file; taskkill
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
import subprocess
import sys
import tempfile
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RUN_WSL = os.path.join(REPO, "Tools", "Debug", "run-wsl.ps1")
SUMMARY = os.path.join(REPO, "Tools", "Debug", "vvl-summary.ps1")
CLOSE_APP = os.path.join(REPO, "Tools", "Debug", "close-app.ps1")
failures = 0


def report(name, ok, detail=""):
    global failures
    if not ok:
        failures += 1
    # The detail (expected / actual) is printed only for NG lines.
    print(f"{'OK' if ok else 'NG'} {name}{(' : ' + detail) if detail and not ok else ''}")


def ps(*args, timeout=60):
    cmd = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", *args]
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    return r.returncode, r.stdout, r.stderr


def check_print_command(tmp):
    log = os.path.join(tmp, "dir with space", "vvl.txt")
    code, out, err = ps(RUN_WSL, "-App", "CrowdApp", "-Configuration", "Release_Vulkan", "-Headless",
                        "-VulkanValidation", "-ValidationLog", log, "-PrintCommand")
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

    code, out, _ = ps(RUN_WSL, "-App", "CrowdApp", "-Configuration", "Release_Vulkan", "-PrintCommand")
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
    code, out, err = ps(SUMMARY, "-Path", log)
    lines = [l.strip() for l in out.strip().splitlines()]
    expected = ["2 Error VUID-A-01", "1 Error VUID-B-02", "1 Warning BestPractices-X", "total=4 ids=3"]
    report("summary counts per VUID", code == 0 and lines == expected, f"expected={expected} actual={lines} err={err.strip()}")


def check_layer_line(tag, applog, start, validation):
    """VulkanGraphicsDeviceSetup.cpp writes "[Vulkan] instance layers: <names|none> ... validationDll=0|1
    messenger=0" after vkCreateInstance; it tells a layer that loaded and stayed silent from one that never
    loaded, which an empty validation log cannot."""
    fresh = os.path.exists(applog) and os.path.getmtime(applog) >= start
    report(f"{tag}: app log written by this run", fresh, applog)
    if not fresh:
        return
    with open(applog, encoding="utf-8", errors="replace") as f:
        lines = [l.strip() for l in f if "[Vulkan] instance layers:" in l]
    line = lines[-1] if lines else ""
    print(f"-- {tag} {line or 'no [Vulkan] instance layers line'}")
    if validation:
        # The name must be in the found list right after "layers:", not only after missing=.
        report(f"{tag}: validation layer loaded (instance layers line)",
               "instance layers: VK_LAYER_KHRONOS_validation" in line and "validationDll=1" in line,
               line or "line missing")
    else:
        report(f"{tag}: no layer without -VulkanValidation (layers: none)",
               "instance layers: none" in line and "validationDll=0" in line, line or "line missing")


def check_launch(tmp, validation=True):
    tag = "launch" if validation else "launch without validation"
    exe = os.path.join(REPO, "Build", "bin", "x64", "Release", "Vulkan", "CrowdApp.exe")
    if not os.path.exists(exe):
        report(f"{tag}: CrowdApp Release_Vulkan exe exists", False, exe)
        return
    log = os.path.join(REPO, "Build", "tmp", "vvl", "scenario_crowd.txt")
    if validation and os.path.exists(log):
        os.remove(log)  # run-wsl.ps1 deletes it too; kept so the check does not depend on that
    start = time.time()
    args = [RUN_WSL, "-App", "CrowdApp", "-Configuration", "Release_Vulkan", "-Headless"]
    if validation:
        args += ["-VulkanValidation", "-ValidationLog", log]
    code, out, err = ps(*args)
    report(f"{tag}: run-wsl.ps1", code == 0 and (not validation or "validation log:" in out),
           f"out={out.strip()} err={err.strip()}")
    time.sleep(20)
    q = subprocess.run(["powershell.exe", "-NoProfile", "-Command",
                        "(Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -eq '%s' }).ProcessId" % exe],
                       capture_output=True, text=True)
    pids = [p for p in q.stdout.split() if p.isdigit()]
    report(f"{tag}: app is running", len(pids) > 0, q.stdout.strip())
    code, out, err = ps(CLOSE_APP, "-ExePath", exe, "-TimeoutSec", "30", timeout=90)
    for line in out.strip().splitlines():
        print(f"-- {line.strip()}")
    if err.strip():
        print(f"-- close-app.ps1 stderr: {err.strip()}")
    report(f"{tag}: closed through WM_CLOSE (not forced)", code == 0 and "method=wm_close" in out,
           f"exit={code} pids={pids}")
    q = subprocess.run(["powershell.exe", "-NoProfile", "-Command",
                        "(Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -eq '%s' }).ProcessId" % exe],
                       capture_output=True, text=True)
    left = [p for p in q.stdout.split() if p.isdigit()]
    report(f"{tag}: no process left", not left, f"left={left}")
    check_layer_line(tag, exe + ".log", start, validation)
    if not validation:
        return
    size = os.path.getsize(log) if os.path.exists(log) else -1
    # Since 2026-11-24 CrowdApp reports no VUID, so a 0-byte log is the normal result.
    report("launch: validation log written", size >= 0, f"path={log} size={size}")
    if size == 0:
        print(f"-- validation log is empty ({log})")
    if size > 0:
        code, out, err = ps(SUMMARY, "-Path", log)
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
    print("PASS" if failures == 0 else f"FAIL ({failures})")
    return 0 if failures == 0 else 1


if __name__ == "__main__":
    sys.exit(main())
