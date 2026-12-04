"""Texture mip cap (CpuTexturePathCache): BC chains drop top mips above SASAMI_TEXTURE_MAX_SIZE.

Checks, on PBRApp (Bistro, 2048^2 BC textures), two launches:
  1. SASAMI_TEXTURE_MAX_SIZE=1024: exe.log has "[TextureMipCap] max top mip 1024", a "trimmed" line, and the last
     "[SceneTexture] BC upload totals ... maxEdge=<n>" (largest top-mip edge over every BC upload) is at most 1024.
  2. SASAMI_TEXTURE_MAX_SIZE=0 (limit off): "max top mip 0", no "trimmed" line, and maxEdge >= 2048.
The variable reaches the app through run-wsl.ps1 -TextureMaxSize. Each run waits until the last totals line stays
unchanged for a few seconds (async model loads add batches), then closes the app through close-app.ps1.

Run:  python -I .claude/scenarios/texture-mip-cap.py [--config Release] [--build]
Expect: exit code 0 and PASS (about 30 seconds per launch with Bistro on Release).
"""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

APP = "PBRApp"
TOTALS = re.compile(r"\[SceneTexture\] BC upload totals n=(\d+).* maxEdge=(\d+)")
STABLE_SEC = 5


def run_once(rep, config, cap, wait_seconds):
    tag = f"cap={cap}"
    exe = lib.exe_path(APP, config)
    log = lib.exe_log_path(APP, config)
    lib.launch(APP, config, extra_args=["-TextureMaxSize", str(cap)])
    text, last, since = "", None, time.time()
    deadline = time.time() + wait_seconds
    while time.time() < deadline:
        text = lib.log_since(log, 0)
        found = TOTALS.findall(text)
        current = found[-1] if found else None
        if current != last:
            last, since = current, time.time()
        elif current and time.time() - since >= STABLE_SEC:
            break
        time.sleep(1.0)
    lib.close_exe_checked(rep, tag, exe)

    rep.report(f"{tag}: BC upload totals settled", last is not None, "no totals line with maxEdge")
    rep.report(f"{tag}: cap logged", f"[TextureMipCap] max top mip {cap} (0 = off), source: SASAMI_TEXTURE_MAX_SIZE" in text)
    max_edge = int(last[1]) if last else 0
    print(f"-- {tag} BC uploads n={last[0] if last else 0} maxEdge={max_edge}")
    if cap > 0:
        rep.report(f"{tag}: trimmed line logged", "[TextureMipCap] trimmed" in text)
        rep.report(f"{tag}: maxEdge <= {cap}", last and max_edge <= cap, f"maxEdge={max_edge}")
    else:
        rep.report(f"{tag}: no trimmed line", "[TextureMipCap] trimmed" not in text)
        rep.report(f"{tag}: maxEdge >= 2048", max_edge >= 2048, f"maxEdge={max_edge}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Debug", "Release", "Release_DX11", "Release_Vulkan", "Release_OpenGL"])
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--wait", type=int, default=180)
    args = ap.parse_args()
    rep = lib.Reporter()
    if args.build:
        r, errors, _ = lib.build_app(APP, args.config)
        rep.report("build", r.returncode == 0 and not errors, "; ".join(errors[:3]))
        if not rep.ok:
            return rep.finish()
    if lib.exe_pids(lib.exe_path(APP, args.config)):
        rep.report("no PBRApp already running", False, "close it first")
        return rep.finish()
    run_once(rep, args.config, 1024, args.wait)
    run_once(rep, args.config, 0, args.wait)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
