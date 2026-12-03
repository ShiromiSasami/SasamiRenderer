"""Scenario for BC-compressed scene texture upload (task 20260823-todo196).

Launches PBRApp (headless, private debug pipe) through Source/NativeTools/Debug/run-wsl.ps1 in --config Release (DX12, default),
Release_DX11, Release_Vulkan or Release_OpenGL (task 20261127-bc-texture-upload-other-backends). Its default scene
loads Bistro (FBX + DDS), so SceneSubmitter should upload those DDS textures as BC blocks; every backend logs the DXGI
format value. Checks:
  - <exe>.log of this run has `[SceneTexture] BC upload #1 fmt=<n> <w>x<h> mips=<m>` with a DXGI BC format value,
  - the last `[SceneTexture] BC upload totals n=<n> fmt<dxgi>=<count>...` line (once it stays unchanged for
    TOTALS_STABLE_SEC) adds up to n, has only DXGI BC values (BC4/BC5 have no sRGB value, so none may appear), and,
    unless the log says the Bistro load failed, has BC5 UNORM (83) at least once,
  - a back-buffer screenshot is not black (mean sRGB luma > MIN_LUMA).
The app this script started is closed with Source/NativeTools/Debug/close-app.ps1 at the end.

  python -I .claude/scenarios/20260823-todo196.py [--config Release|Release_DX11|Release_Vulkan|Release_OpenGL]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import os
import re
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

REPO = lib.REPO
APP = "PBRApp"
CONFIGS = ["Release", "Release_DX11", "Release_OpenGL", "Release_Vulkan"]
CONFIG = "Release"
SHOT_DIR = ""
EXE_LOG = ""
MIN_LUMA = 1.0
# DXGI_FORMAT values of BC1/3/4/5/7 (UNORM, UNORM_SRGB, SNORM for BC4/5), as the log prints the DXGI format.
DXGI_BC_FORMATS = {71, 72, 77, 78, 80, 81, 83, 84, 98, 99}
BC_LINE = re.compile(r"\[SceneTexture\] BC upload #1 fmt=(\d+) (\d+)x(\d+) mips=(\d+)")
# Running totals after each upload batch that added BC textures; the last one of the run is the final count.
TOTALS_LINE = re.compile(r"\[SceneTexture\] BC upload totals n=(\d+)((?: fmt\d+=\d+)*)")
TOTALS_STABLE_SEC = 5.0
DXGI_BC5_UNORM = 83

def read_run_log(start_time):
    """The exe log of this run: the app rewrites the file at start, so it counts once written after launch."""
    if not os.path.exists(EXE_LOG) or os.path.getmtime(EXE_LOG) < start_time:
        return ""
    with open(EXE_LOG, "rb") as f:
        return f.read().decode("utf-8", "replace")


def main():
    global CONFIG, SHOT_DIR, EXE_LOG
    parser = argparse.ArgumentParser()
    parser.add_argument("--config", default="Release", choices=CONFIGS)
    CONFIG = parser.parse_args().config
    SHOT_DIR = os.path.join(REPO, "Build", "tmp", "todo196_scenario", CONFIG)
    EXE_LOG = lib.exe_log_path(APP, CONFIG)
    rep = lib.Reporter()
    report = rep.report

    pipe_name = f"SasamiRenderer.Todo196Scenario.{os.getpid()}"
    os.makedirs(SHOT_DIR, exist_ok=True)
    start_time = time.time()
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, CONFIG, pipe_name)
        print(f"-- launched {APP} {CONFIG} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)

        ready, reply = lib.wait_ready(pipe, "app.ui hide", 180)
        if not report(f"pipe ready ({lib.READY_STREAK} x app.ui hide -> OK in a row)", ready,
                      f"last reply: {reply}"):
            return 1

        # Textures are uploaded with the first submission after the scene load; give it a moment.
        match = None
        deadline = time.time() + 30
        while time.time() < deadline and not match:
            match = BC_LINE.search(read_run_log(start_time))
            if not match:
                time.sleep(1.0)
        if match:
            fmt, w, h, mips = (int(g) for g in match.groups())
            print(f"-- first BC upload: fmt={fmt} {w}x{h} mips={mips}")
            report("exe log has a BC upload (DXGI BC format, width/height multiples of 4, mips >= 1)",
                   fmt in DXGI_BC_FORMATS and w % 4 == 0 and h % 4 == 0 and mips >= 1, match.group(0))
        else:
            report("exe log has `[SceneTexture] BC upload #1`", False, f"not found in {EXE_LOG}")

        # Wait until the last totals line stops changing (async model loads keep adding batches).
        last, since = None, time.time()
        deadline = time.time() + 60
        while time.time() < deadline:
            found = TOTALS_LINE.findall(read_run_log(start_time))
            current = found[-1] if found else None
            if current != last:
                last, since = current, time.time()
            elif current and time.time() - since >= TOTALS_STABLE_SEC:
                break
            time.sleep(1.0)
        if last:
            total = int(last[0])
            by_format = {int(k): int(v) for k, v in re.findall(r"fmt(\d+)=(\d+)", last[1])}
            print(f"-- BC upload totals: n={total} " + " ".join(f"fmt{k}={v}" for k, v in sorted(by_format.items())))
            report("totals add up to n", sum(by_format.values()) == total, f"sum={sum(by_format.values())} n={total}")
            # BC4/BC5 have no sRGB DXGI value; anything outside the known BC set would be a wrong format.
            unknown = {k: v for k, v in by_format.items() if k not in DXGI_BC_FORMATS}
            report("no BC upload with a non-BC / non-existent sRGB DXGI value", not unknown, f"{unknown}")
            # PBRApp's default scene loads Bistro synchronously (RenderingAppScene.cpp) and logs only a failure.
            bistro = "Bistro model load failed" not in read_run_log(start_time)
            print(f"-- Bistro loaded in this run: {bistro}")
            if bistro:
                report(f"BC5 UNORM (fmt{DXGI_BC5_UNORM}) uploaded at least once",
                       by_format.get(DXGI_BC5_UNORM, 0) >= 1, f"{by_format}")
        else:
            report("exe log has `[SceneTexture] BC upload totals`", False, f"not found in {EXE_LOG}")

        time.sleep(1.0)
        path = lib.capture(pipe, os.path.join(SHOT_DIR, "default.png"))
        (luma,) = lib.mean_luma([path], SHOT_DIR)
        report(f"screenshot mean luma {luma:.2f} > {MIN_LUMA}", luma > MIN_LUMA)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(started)
    print(f"-- shots in {SHOT_DIR}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
