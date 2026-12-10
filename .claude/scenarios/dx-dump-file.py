"""Scenario: Agility SDK 1.620 is loaded from <exeDir>\\D3D12\\ and DirectX Dump Files are set up (task 20261116-dx-dump-files).

Checks:
  - source: every vcxproj that imports Microsoft.Direct3D.D3D12 uses 1.620.2 (none 1.616.1), packages.config says
    1.620.2, the DX12 device is created through ID3D12SDKConfiguration1::CreateDeviceFactory with a fallback to
    D3D12CreateDevice, and it calls GpuDumpFile::Enable.
  - --build: <app> builds with build-app.ps1, and <exeDir>\\D3D12\\D3D12Core.dll is version 1.620.x.
  - --launch: two headless runs from defaults (fresh_session):
      agility:    D3D12Core.dll is loaded from <exeDir>\\D3D12\\, exe.log has a "[DumpFile] enabled" or a
                  "[DumpFile] unavailable: this Windows build" line (not the CheckFeatureSupport failure, which
                  means the Agility runtime was not used), a screenshot is not black, [Exit] is logged.
      no-agility: <exeDir>\\D3D12 renamed aside for the run (put back afterwards): D3D12Core.dll is not loaded from
                  it, exe.log has a "[DumpFile]" line, the screenshot is not black and its mean luma is within 3 of
                  the agility run.
    Debug additionally needs "D3D12 debug layer enabled." in both runs.

  - --hang (Debug only): one more run that sends "gpu.hang confirm" (a compute kernel past the TDR limit). exe.log
    must show "[DumpFile] device removed: errorCode=0x00000007" and "[DumpFile] written: ... copied=1", and the
    .dxdmp copy under Build\\tmp\\dxdump\\ must be non-empty. The runtime's own copy stays in
    %LOCALAPPDATA%\\CrashDumps (RetainDumpFile). Opening the .dxdmp in PIX stays a manual step.

  python -I .claude/scenarios/dx-dump-file.py [--build] [--launch] [--hang] [--app PBRApp] [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass. Screenshots go to a temp folder that is removed.
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

VERSION = "1.620.2"


def read(rel):
    with open(os.path.join(lib.REPO, rel), encoding="utf-8-sig") as f:
        return f.read()


def check_source(rep):
    projects = [p for p in glob.glob(os.path.join(lib.REPO, "*.vcxproj")) if "Microsoft.Direct3D.D3D12" in open(p, encoding="utf-8-sig").read()]
    stale = [os.path.basename(p) for p in projects if "Microsoft.Direct3D.D3D12.1.616.1" in open(p, encoding="utf-8-sig").read()]
    newer = [os.path.basename(p) for p in projects if f"Microsoft.Direct3D.D3D12.{VERSION}" in open(p, encoding="utf-8-sig").read()]
    rep.report(f"all {len(projects)} D3D12 package projects use {VERSION}", projects and not stale and len(newer) == len(projects),
               f"stale={stale} newer={len(newer)}")
    rep.report(f"packages.config pins {VERSION}", f'version="{VERSION}"' in read("Libraries/packages.config"))
    init = read("Source/Renderer/Backends/DirectX12/Dx12GraphicsDeviceInit.cpp")
    rep.report("Dx12GraphicsDevice::Initialize creates the device through the Agility SDK factory with an OS fallback",
               "CreateDeviceFactory(D3D12_SDK_VERSION" in init and "factory->CreateDevice(" in init and "createDevice(nullptr)" in init)
    rep.report("Dx12GraphicsDevice::Initialize calls GpuDumpFile::Enable", "GpuDumpFile::Enable(m_device.Get())" in init)


def file_version(path):
    r = subprocess.run(["powershell.exe", "-NoProfile", "-Command", f"(Get-Item '{path}').VersionInfo.FileVersion"],
                       capture_output=True, text=True)
    return r.stdout.strip()


def loaded_core_paths(exe):
    """Paths of D3D12Core.dll loaded by the running exe."""
    ps = ("Get-CimInstance Win32_Process | Where-Object { $_.ExecutablePath -eq '%s' } | ForEach-Object { "
          "(Get-Process -Id $_.ProcessId).Modules | Where-Object { $_.ModuleName -eq 'D3D12Core.dll' } | "
          "ForEach-Object { $_.FileName } }" % exe)
    r = subprocess.run(["powershell.exe", "-NoProfile", "-Command", ps], capture_output=True, text=True)
    return [line.strip() for line in r.stdout.splitlines() if line.strip()]


def wait_running(pipe, seconds):
    """app.ready answers OK ready=0 during boot; wait for ready=1."""
    deadline = time.time() + seconds
    reply = ""
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "app.ready")
        if lib.field(reply, "ready") == "1":
            return True, reply
        time.sleep(1.0)
    return False, reply


def run_once(rep, app, config, tag, work, ready_timeout):
    """One headless launch; returns (mean luma or None, [DumpFile] lines, loaded D3D12Core paths)."""
    exe = lib.exe_path(app, config)
    applog = lib.exe_log_path(app, config)
    result = {"luma": None, "cores": []}

    def body(pipe, rep):
        ready, reply = wait_running(pipe, ready_timeout)
        if not rep.report(f"[{tag}] app.ready -> ready=1", ready, reply):
            return
        result["cores"] = loaded_core_paths(exe)
        png = lib.capture(pipe, os.path.join(work, f"{tag}.png"), timeout=30)
        result["luma"] = lib.mean_luma([png], work)[0]

    start = time.time()
    with lib.fresh_session(app, tuple(f"{app}{ext}" for ext in (".scene", ".settings.ini", ".gi_probe_cache.bin"))):
        lib.launch_checked(rep, app, config, "app.ready", body, ready_timeout, f"DxDump.{tag}")
    text = lib.log_since(applog, 0) if os.path.isfile(applog) and os.path.getmtime(applog) >= start - 1.0 else ""
    dump_lines = [l for l in text.splitlines() if l.startswith("[DumpFile]")]
    print(f"-- [{tag}] {dump_lines[0] if dump_lines else '(no [DumpFile] line)'}")
    rep.report(f"[{tag}] exe.log has no Present failed line", "Present failed" not in text)
    if config == "Debug":
        rep.report(f"[{tag}] D3D12 debug layer enabled", "D3D12 debug layer enabled." in text)
    return result["luma"], dump_lines, result["cores"]


def check_launch(rep, app, config, ready_timeout):
    d3d12_dir = os.path.join(lib.exe_dir(config), "D3D12")
    aside = d3d12_dir + ".scenario-off"
    if not rep.report("D3D12 folder present and not left aside by an earlier run", os.path.isdir(d3d12_dir) and not os.path.exists(aside),
                      f"{d3d12_dir} / {aside}"):
        return
    work = tempfile.mkdtemp(prefix="dx-dump-file-", dir=os.path.join(lib.REPO, "Build", "tmp"))
    try:
        luma_a, lines_a, cores_a = run_once(rep, app, config, "agility", work, ready_timeout)
        own_core = os.path.normcase(os.path.join(d3d12_dir, "D3D12Core.dll"))
        rep.report("[agility] D3D12Core.dll loaded from <exeDir>\\D3D12\\", any(os.path.normcase(c) == own_core for c in cores_a), f"{cores_a}")
        rep.report("[agility] exe.log has [DumpFile] enabled / unavailable-by-OS",
                   any(l.startswith("[DumpFile] enabled") or l.startswith("[DumpFile] unavailable: this Windows build") for l in lines_a), f"{lines_a}")
        rep.report("[agility] screenshot is not black", luma_a is not None and luma_a > 5.0, f"luma={luma_a}")

        os.replace(d3d12_dir, aside)
        try:
            luma_b, lines_b, cores_b = run_once(rep, app, config, "no-agility", work, ready_timeout)
        finally:
            os.replace(aside, d3d12_dir)
        rep.report("[no-agility] D3D12Core.dll not loaded from the exe folder",
                   not any(os.path.normcase(c).startswith(os.path.normcase(lib.exe_dir(config))) for c in cores_b), f"{cores_b}")
        rep.report("[no-agility] exe.log has a [DumpFile] line", bool(lines_b))
        rep.report("[no-agility] screenshot is not black and matches the agility run (mean luma within 3)",
                   luma_a is not None and luma_b is not None and luma_b > 5.0 and abs(luma_a - luma_b) <= 3.0,
                   f"agility={luma_a} no-agility={luma_b}")
    finally:
        shutil.rmtree(work, ignore_errors=True)


def check_hang(rep, app, config, ready_timeout):
    """gpu.hang confirm on the Agility runtime: a TDR, then [DumpFile] written: with a non-empty copy."""
    applog = lib.exe_log_path(app, config)
    found = {}

    def body(pipe, rep):
        ready, reply = wait_running(pipe, ready_timeout)
        if not rep.report("[hang] app.ready -> ready=1", ready, reply):
            return
        # No point resetting the GPU when the runtime already said it cannot write a dump.
        if not rep.report("[hang] exe.log has [DumpFile] enabled before the hang", "[DumpFile] enabled" in lib.log_since(applog, 0)):
            return
        reply = pipe.send("gpu.hang confirm")
        if not rep.report("[hang] gpu.hang confirm -> OK", reply.startswith("OK"), reply):
            return
        match = lib.wait_log(applog, r"\[DumpFile\] written: (.+?) copy=(.+?) copied=(\d)", 90)
        if rep.report("[hang] exe.log has [DumpFile] written: within 90 s", match, "see the -- lines below"):
            found["copy"] = match.group(2)
            found["copied"] = match.group(3)
        lib.wait_log(applog, r"\[DumpFile\] dump (finished|not written)", 30)

    with lib.fresh_session(app, tuple(f"{app}{ext}" for ext in (".scene", ".settings.ini", ".gi_probe_cache.bin"))):
        lib.launch_checked(rep, app, config, "app.ready", body, ready_timeout, "DxDump.hang")
    text = lib.log_since(applog, 0)
    for line in text.splitlines():
        if line.startswith(("[DumpFile]", "[GpuHang]")):
            print(f"-- {line}")
    rep.report("[hang] device removed as a hang (errorCode 7 / DEVICE_HUNG)", "[DumpFile] device removed: errorCode=0x00000007" in text)
    copy = found.get("copy", "")
    in_dxdump = os.path.normcase(os.path.dirname(copy)) == os.path.normcase(os.path.join(lib.REPO, "Build", "tmp", "dxdump"))
    rep.report("[hang] the .dxdmp copy under Build\\tmp\\dxdump\\ is non-empty",
               found.get("copied") == "1" and in_dxdump and copy.lower().endswith(".dxdmp") and os.path.isfile(copy) and os.path.getsize(copy) > 0,
               f"copy={copy!r} copied={found.get('copied')}")
    if copy and os.path.isfile(copy):
        print(f"-- dump copy: {copy} ({os.path.getsize(copy)} bytes); open it in PIX 2610.28+")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--launch", action="store_true")
    ap.add_argument("--hang", action="store_true", help="Debug only: gpu.hang confirm raises a TDR and a dump must be written")
    ap.add_argument("--app", default="PBRApp")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    check_source(rep)
    if args.build:
        proc, errors, exists = lib.build_app(args.app, args.config)
        rep.report(f"build {args.app} {args.config}", proc.returncode == 0 and not errors and exists,
                   f"exit={proc.returncode} errors={errors[:3]} log={exists}")
        core = os.path.join(lib.exe_dir(args.config), "D3D12", "D3D12Core.dll")
        version = file_version(core) if os.path.isfile(core) else ""
        rep.report("D3D12\\D3D12Core.dll next to the exe is 1.620.x", re.match(r"1\.620\.", version), f"{core}: {version!r}")
    if args.launch:
        check_launch(rep, args.app, args.config, args.ready_timeout)
    if args.hang:
        if rep.report("--hang needs --config Debug (gpu.hang is registered in Debug builds only)", args.config == "Debug"):
            check_hang(rep, args.app, args.config, args.ready_timeout)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
