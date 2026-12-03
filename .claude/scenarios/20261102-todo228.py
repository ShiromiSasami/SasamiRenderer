"""Scenario for GPU-metered auto exposure (task 20261102-todo228).

Launches PBRApp Release (headless, private debug pipe) through Source/NativeTools/Debug/run-wsl.ps1, hides the UI, looks down the
dark Sponza corridor (camera.setTarget 0 3 3, yaw 1.2 pitch 0.15, sun light.dir 40 57) and checks:
  - `render.exposure auto off` -> auto=0 and exposure == manual (the old path),
  - `render.exposure auto on` -> after a few frames reads > 0, avgLum > 0 and exposure > manual (the corridor is dark),
  - mean luma of the back buffer with auto on is at least MIN_LUMA_GAIN x the auto-off shot,
  - comp=1 doubles the target exposure (ratio within RATIO_TOL of 2),
  - invalid settings (min > max, key=0) return ERR,
  - `render.exposure auto off` puts exposure back to manual.
The app this script started is closed with Source/NativeTools/Debug/close-app.ps1 at the end.

  python -I .claude/scenarios/20261102-todo228.py

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

SHOT_DIR = os.path.join(lib.REPO, "Build", "tmp", "todo228_scenario")
APP = "PBRApp"
CONFIG = "Release"
ADAPT_SECONDS = 3.0
# Measured 2026-11-25: manual 3.5 -> auto ~73 raised the mean sRGB luma 12.8 -> 137 (10.7x). The bound is kept low
# because the tone map compresses highlights and the gain depends on the view.
MIN_LUMA_GAIN = 1.1
RATIO_TOL = 0.25

def mean_luma(paths):
    return lib.mean_luma(paths, SHOT_DIR)


fields = lib.parse_status


def main():
    rep = lib.Reporter()
    report = rep.report

    pipe_name = f"SasamiRenderer.Todo228Scenario.{os.getpid()}"
    os.makedirs(SHOT_DIR, exist_ok=True)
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

        def send(cmd):
            return lib.send_retry(pipe, cmd)

        for cmd in ["camera.setTarget 0 3 3", "camera.setYawPitch 1.2 0.15", "light.dir 40 57"]:
            r = send(cmd)
            report(cmd, r.startswith("OK"), f"got: {r}")

        def capture(name):
            return lib.capture(pipe, os.path.join(SHOT_DIR, name + ".png"))

        r = send("render.exposure auto off")
        f = fields(r)
        print(f"-- off: {r}")
        report("auto off: auto=0 and exposure == manual",
               r.startswith("OK") and f.get("auto") == "0" and f.get("exposure") == f.get("manual"), r)
        time.sleep(1.0)
        off_png = capture("auto_off")

        # max is high so that neither comp=0 nor comp=1 is clamped (avgLum here is ~0.003 -> target ~70).
        r = send("render.exposure auto on key=0.18 comp=0 min=0.05 max=1024 speed=3")
        report("auto on accepted", r.startswith("OK") and fields(r).get("auto") == "1", r)
        time.sleep(ADAPT_SECONDS)
        r = send("render.exposure auto status")
        f = fields(r)
        print(f"-- on: {r}")
        exposure = float(f.get("exposure", "0"))
        manual = float(f.get("manual", "0"))
        report("auto on: ready=1 reads>0 avgLum>0",
               f.get("ready") == "1" and int(f.get("reads", "0")) > 0 and float(f.get("avgLum", "0")) > 0, r)
        report(f"auto on: exposure {exposure:.3f} > manual {manual:.3f} in the dark corridor", exposure > manual, r)
        on_png = capture("auto_on")
        target0 = float(f.get("target", "0"))

        luma_off, luma_on = mean_luma([off_png, on_png])
        print(f"-- mean luma off={luma_off:.2f} on={luma_on:.2f}")
        report(f"mean luma on/off {luma_on / max(luma_off, 1e-6):.2f} >= {MIN_LUMA_GAIN}",
               luma_on >= MIN_LUMA_GAIN * luma_off)

        r = send("render.exposure auto comp=1")
        time.sleep(1.0)
        r = send("render.exposure auto status")
        target1 = float(fields(r).get("target", "0"))
        if target1 >= 1024:
            report("comp=1 target below max", False, "target clamped at max")
        ratio = target1 / max(target0, 1e-6)
        print(f"-- comp=1: {r}")
        report(f"comp=1 target ratio {ratio:.3f} ~ 2 (+-{RATIO_TOL})", abs(ratio - 2.0) <= RATIO_TOL)

        r = send("render.exposure auto min=4 max=2")
        report("min > max -> ERR", r.startswith("ERR"), r)
        r = send("render.exposure auto key=0")
        report("key=0 -> ERR", r.startswith("ERR"), r)

        r = send("render.exposure auto off")
        f = fields(r)
        report("auto off again: exposure == manual", f.get("auto") == "0" and f.get("exposure") == f.get("manual"), r)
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
