"""Probe debug spheres on the sparse GI probe layout do not hang the GPU (task 20261205-gi-sparse-device-hung).

Until 2026-12-06 DebugProbeGrid_PS discarded grid points without a stored probe but its SH loads still ran for them
at probe index (uint)-1, past the t10 root SRV: Release hung (DEVICE_HUNG) on the first sphere frame of a sparse layout.
No bake is needed: the spheres are drawn for every grid point once the layout exists.
What it checks:
  - render.gisparse 1 answers OK with 0 < probes < gridProbes (so discarded points exist)
  - three rounds of render.gi probes 1 -> screenshot -> render.gputime has DebugProbeGrid > 0 ms -> render.gi probes 0
  - exe.log of this run has an [Exit] line and no "Present failed" (device removed / hung)
PBRApp saves its scene / settings / probe cache on exit; the script copies them before launch and puts them back.
Run:      python -I .claude/scenarios/gi-probe-spheres-sparse.py [--config Release|Debug]   (about 1 minute)
Expected: one OK / NG line per check, last line PASS, exit code 0.
"""
import argparse
import os
import re
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

APP = "PBRApp"
SAVED = ["PBRApp.scene", "PBRApp.settings.ini", "PBRApp.gi_probe_cache.bin"]
ROUNDS = 3


def body(pipe, rep, work):
    reply = lib.send_retry(pipe, "render.gisparse 1")
    probes, grid = lib.num(reply, "probes"), lib.num(reply, "gridProbes")
    rep.report("render.gisparse 1: 0 < probes < gridProbes",
               probes is not None and grid is not None and 0 < probes < grid, reply)
    for cmd in ("camera.setTarget 60 40 -40", "camera.setYawPitch 0 0.7"):
        lib.send_retry(pipe, cmd)
    lib.check(pipe, rep, "render.gbuffer 0", "OK", lambda r: r.startswith("OK"))
    for i in range(ROUNDS):
        lib.check(pipe, rep, "render.gi probes 1", f"round {i}: probes=1", lambda r: lib.field(r, "probes") == "1")
        time.sleep(2.0)
        lib.capture(pipe, os.path.join(work, f"spheres_{i}.png"))  # raises (one NG line) once the device is gone
        gpu = lib.send_retry(pipe, "render.gputime")
        m = re.search(r"DebugProbeGrid_\d+=([0-9.]+)", gpu)
        ms = float(m.group(1)) if m else None
        rep.report(f"round {i}: DebugProbeGrid GPU time > 0 ms", ms is not None and ms > 0.0, f"ms={ms}")
        lib.check(pipe, rep, "render.gi probes 0", f"round {i}: probes=0", lambda r: lib.field(r, "probes") == "0")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    args = ap.parse_args()
    rep = lib.Reporter()
    # The session files are shared by every configuration: refuse before backing them up if any PBRApp runs.
    others = lib.app_pids(APP)
    if not rep.report(f"no other {APP}.exe is running", not others, f"pids {sorted(others)}"):
        return rep.finish()
    tmp_root = os.path.join(lib.REPO, "Build", "tmp")
    os.makedirs(tmp_root, exist_ok=True)
    work = tempfile.mkdtemp(prefix="gi_spheres_", dir=tmp_root)
    for name in SAVED:
        src = os.path.join(lib.REPO, name)
        if os.path.exists(src):
            shutil.copy2(src, os.path.join(work, name))
    try:
        lib.launch_checked(rep, APP, args.config, "render.gibake", lambda p, r: body(p, r, work), 90, "gispheres")
    finally:
        for name in SAVED:
            saved, target = os.path.join(work, name), os.path.join(lib.REPO, name)
            if os.path.exists(saved):
                shutil.copy2(saved, target)
            elif os.path.exists(target):
                os.remove(target)
        shutil.rmtree(work, ignore_errors=True)
    log = lib.log_since(lib.exe_log_path(APP, args.config), 0)
    bad = [line for line in log.splitlines() if "Present failed" in line]
    rep.report("exe.log has no Present failed (device removed)", not bad,
               f"{len(bad)} lines, first: {bad[0]}" if bad else "")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
