"""Scenario for the watercolor post process on screen (task verify-improve-watercolor-capture-scenario).

Launches ToonApp (default Release, headless, private debug pipe) through Source/NativeTools/Debug/run-wsl.ps1, hides the UI,
places the camera as in task 20261108-watercolor-w2-toon-hard, captures the back buffer for several
render.watercolor settings into Build/tmp/watercolor_capture_scenario/<config>/ and compares each with the
`render.watercolor 1` shot through Source/NativeTools/Debug/imgdiff.ps1. ToonApp's default scene is static, so two shots of
the same setting are identical (LEARNINGS.md). Checks:
  - the watercolor is on at all (off vs on differs),
  - wobble=0 dry=0 equals `render.watercolor 1` (changedPx 0),
  - changedPx grows with dry 0.25 < 0.5 < 0.75 < 1 and dry 0.5 is 30-70% of dry 1,
  - dry 0.6 changes no pixel in the sky (y < 220) or on the floor (y 470-640).
The app this script started is closed at the end (close-app.ps1; the pipe has no quit command).

  python -I .claude/scenarios/verify-improve-watercolor-capture-scenario.py [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

SHOT_DIR = os.path.join(lib.REPO, "Build", "tmp", "watercolor_capture_scenario")
APP = "ToonApp"
SETTLE_SECONDS = 0.5  # frames to let a setting reach the back buffer before capturing
SKY_ROWS = (0, 220)
FLOOR_ROWS = (470, 640)
DRY_STEPS = ["0.25", "0.5", "0.75", "1"]


def imgdiff(a, b, rows=None):
    """Returns (changedPx, pixels, line) of imgdiff.ps1 for a against b, optionally within rows [from, to)."""
    _, changed, out = lib.imgdiff(a, b, rows)
    line = out.strip().splitlines()[0] if out.strip() else ""
    pixels = lib.num(out, "pixels")
    if changed is None or pixels is None:
        raise RuntimeError(f"imgdiff output not understood: {line}")
    return changed, int(pixels), line


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    report = rep.report

    pipe_name = f"SasamiRenderer.WatercolorScenario.{os.getpid()}"
    shot_dir = os.path.join(SHOT_DIR, args.config)
    os.makedirs(shot_dir, exist_ok=True)
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, args.config, pipe_name)
        print(f"-- launched {APP} {args.config} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)

        ready, reply = lib.wait_ready(pipe, "app.ui hide", args.ready_timeout)
        if not report(f"pipe ready ({lib.READY_STREAK} x app.ui hide -> OK in a row)", ready,
                      f"last reply: {reply}"):
            return 1

        def send(cmd):
            # Every command below is safe to run twice, so a timed-out one is resent.
            return lib.send_retry(pipe, cmd)

        for cmd in ["camera.setTarget 0 1.5 -7.5", "camera.setYawPitch 0 0.15"]:
            r = send(cmd)
            report(cmd, r.startswith("OK"), f"got: {r}")

        def capture(name, setting):
            r = send(setting)
            if not r.startswith("OK"):
                raise RuntimeError(f"{setting} -> {r}")
            time.sleep(SETTLE_SECONDS)
            path = lib.capture(pipe, os.path.join(shot_dir, name + ".png"))
            print(f"-- {name}: {setting}")
            return path

        base = capture("on", "render.watercolor 1")
        off = capture("off", "render.watercolor 0")
        w1 = capture("wobble0_dry0", "render.watercolor 1 wobble=0 dry=0")
        dry = {d: capture(f"dry{d}", f"render.watercolor 1 wobble=0 dry={d}") for d in DRY_STEPS}
        dry06 = capture("dry0.6", "render.watercolor 1 wobble=0 dry=0.6")
        send("render.watercolor 1 wobble=0 dry=0")

        changed, total, line = imgdiff(off, base)
        report("watercolor off vs on differs", changed > 0, line)

        changed, total, line = imgdiff(w1, base)
        report("wobble=0 dry=0 vs render.watercolor 1 -> changedPx 0", changed == 0, line)

        counts = {}
        for d in DRY_STEPS:
            counts[d], total, line = imgdiff(dry[d], base)
            print(f"-- dry={d}: changedPx={counts[d]} of {total}")
        seq = [counts[d] for d in DRY_STEPS]
        report("changedPx increases with dry 0.25 < 0.5 < 0.75 < 1",
               all(a < b for a, b in zip(seq, seq[1:])), f"got {seq}")
        ratio = counts["0.5"] / counts["1"] if counts["1"] else 0.0
        report(f"dry=0.5 / dry=1 within 30-70% ({ratio:.0%})", 0.30 <= ratio <= 0.70,
               f"expected 0.30-0.70, got {ratio:.3f}")

        for label, rows in (("sky (y<220)", SKY_ROWS), ("floor (y 470-640)", FLOOR_ROWS)):
            changed, total, line = imgdiff(dry06, base, rows)
            report(f"dry=0.6 changes no pixel in the {label}", changed == 0, f"expected 0, got {line}")
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(started)
    print(f"-- shots in {shot_dir}")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
