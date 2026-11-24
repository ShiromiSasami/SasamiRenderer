"""Scenario for task 20261124-vulkan-validation-flush-vertex-input.

Checks without launching anything (code reading):
  1. imgui_impl_vulkan.cpp flushes the texture upload with VK_WHOLE_SIZE (VUID-VkMappedMemoryRange-size-01390).
  2. The skinned AO prepass pipeline feeds JOINTS_0 / WEIGHTS_0 at locations 2 / 3, as
     NativeAoPrepassSkinned.hlsl's VSInput declares them (VUID-VkGraphicsPipelineCreateInfo-Input-07904).
With --launch (needs the Release_Vulkan exes; build them first with build-app.ps1):
  3. Starts CrowdApp and PBRApp headless with -VulkanValidation, waits, closes them with close-app.ps1,
     and checks the validation log contains neither VUID. The other VUIDs are printed, not judged.
     The exe.log line "[Vulkan] instance layers:" must name VK_LAYER_KHRONOS_validation with
     validationDll=1, so an empty validation log means the layer ran and reported nothing.
Exit code 0 when every step is OK.
"""
import argparse
import os
import re
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RUN_WSL = os.path.join(REPO, "Tools", "Debug", "run-wsl.ps1")
SUMMARY = os.path.join(REPO, "Tools", "Debug", "vvl-summary.ps1")
CLOSE_APP = os.path.join(REPO, "Tools", "Debug", "close-app.ps1")
VUIDS = ["VUID-VkMappedMemoryRange-size-01390", "VUID-VkMappedMemoryRange-size-01389",
         "VUID-VkGraphicsPipelineCreateInfo-Input-07904"]
failures = 0


def report(name, ok, detail=""):
    global failures
    if not ok:
        failures += 1
    print(f"{'OK' if ok else 'NG'} {name}{(' : ' + detail) if detail and not ok else ''}")


def read(rel):
    with open(os.path.join(REPO, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def check_code():
    imgui = read("Libraries/imgui-master/backends/imgui_impl_vulkan.cpp")
    report("imgui texture upload flush uses VK_WHOLE_SIZE",
           re.search(r"range\[0\]\.size\s*=\s*VK_WHOLE_SIZE;", imgui) is not None)
    report("imgui no longer flushes upload_size",
           re.search(r"range\[0\]\.size\s*=\s*upload_size;", imgui) is None)
    report("imgui maps the upload memory whole (a VK_WHOLE_SIZE flush must end at the memory end, 01389)",
           re.search(r"vkMapMemory\(v->Device, upload_buffer_memory, 0, VK_WHOLE_SIZE,", imgui) is not None)

    shader = read("Shaders/Backend/Native/NativeAoPrepassSkinned.hlsl")
    m = re.search(r"struct VSInput\s*\{(.*?)\};", shader, re.S)
    semantics = re.findall(r":\s*(\w+)\s*;", m.group(1)) if m else []
    report("skinned AO prepass VSInput is POSITION, NORMAL, JOINTS_0, WEIGHTS_0",
           [s.upper() for s in semantics] == ["POSITION", "NORMAL", "JOINTS_0", "WEIGHTS_0"], f"{semantics}")

    pipe = read("Source/Renderer/Backends/Vulkan/VulkanAmbientOcclusionPipelines.cpp")
    report("AO prepass pipeline feeds JOINTS_0 at location 2",
           re.search(r"MakeNativeMeshAttribute\(2,\s*VK_FORMAT_R8G8B8A8_UINT,", pipe) is not None)
    report("AO prepass pipeline feeds WEIGHTS_0 at location 3",
           re.search(r"MakeNativeMeshAttribute\(3,\s*VK_FORMAT_R32G32B32A32_SFLOAT,", pipe) is not None)


def process_ids(exe):
    q = subprocess.run(["powershell.exe", "-NoProfile", "-Command",
                        "(Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -eq '%s' }).ProcessId" % exe],
                       capture_output=True, text=True)
    return [p for p in q.stdout.split() if p.isdigit()]


def check_layer_line(app, applog):
    """An empty validation log proves nothing unless the layer loaded: VulkanGraphicsDeviceSetup.cpp writes
    "[Vulkan] instance layers: ... validationDll=0|1 messenger=0" after vkCreateInstance."""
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
    vlog = os.path.join(REPO, "Build", "tmp", "vvl", f"scenario_flush_vertex_input_{app}.txt")
    if os.path.exists(vlog):
        os.remove(vlog)  # run-wsl.ps1 deletes it too; kept so the check does not depend on that
    applog = exe + ".log"
    start = time.time()
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", RUN_WSL,
                        "-App", app, "-Configuration", "Release_Vulkan", "-Headless",
                        "-VulkanValidation", "-ValidationLog", vlog],
                       capture_output=True, text=True, timeout=60)
    report(f"{app}: run-wsl.ps1", r.returncode == 0 and "validation log:" in r.stdout,
           f"out={r.stdout.strip()} err={r.stderr.strip()}")
    time.sleep(20)
    report(f"{app}: app is running after 20 s", len(process_ids(exe)) > 0)
    c = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", CLOSE_APP,
                        "-ExePath", exe, "-TimeoutSec", "30"], capture_output=True, text=True, timeout=90)
    for line in c.stdout.strip().splitlines():
        print(f"-- {app} {line.strip()}")
    # A forced close may cut the layer's file short, so a 0-byte log would prove nothing.
    report(f"{app}: closed through WM_CLOSE (not forced)", c.returncode == 0 and "method=wm_close" in c.stdout,
           f"exit={c.returncode}")
    report(f"{app}: no process left", not process_ids(exe))
    fresh = os.path.exists(applog) and os.path.getmtime(applog) >= start
    report(f"{app}: app log written by this run", fresh, applog)
    if fresh:
        check_layer_line(app, applog)
    if not os.path.exists(vlog):
        report(f"{app}: validation log written", False, vlog)
        return
    with open(vlog, encoding="utf-8", errors="replace") as f:
        text = f.read()
    if text.strip():
        s = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", SUMMARY,
                            "-Path", vlog], capture_output=True, text=True)
        print(f"-- {app} validation summary ({vlog}):")
        print(s.stdout.strip())
    else:
        print(f"-- {app} validation log is empty ({vlog})")
    for vuid in VUIDS:
        n = text.count(vuid)
        report(f"{app}: no {vuid}", n == 0, f"count={n}")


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
