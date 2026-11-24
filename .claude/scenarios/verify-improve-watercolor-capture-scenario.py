"""Scenario for the watercolor post process on screen (task verify-improve-watercolor-capture-scenario).

Launches ToonApp (default Release, headless, private debug pipe) through Tools/Debug/run-wsl.ps1, hides the UI,
places the camera as in task 20261108-watercolor-w2-toon-hard, captures the back buffer for several
render.watercolor settings into Build/tmp/watercolor_capture_scenario/<config>/ and compares each with the
`render.watercolor 1` shot through Tools/Debug/imgdiff.ps1. ToonApp's default scene is static, so two shots of
the same setting are identical (LEARNINGS.md). Checks:
  - the watercolor is on at all (off vs on differs),
  - wobble=0 dry=0 equals `render.watercolor 1` (changedPx 0),
  - changedPx grows with dry 0.25 < 0.5 < 0.75 < 1 and dry 0.5 is 30-70% of dry 1,
  - dry 0.6 changes no pixel in the sky (y < 220) or on the floor (y 470-640).
The app this script started is stopped at the end (the pipe has no quit command).

  python -I .claude/scenarios/verify-improve-watercolor-capture-scenario.py [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import csv
import io
import os
import re
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RUN_WSL = os.path.join(REPO, "Tools", "Debug", "run-wsl.ps1")
IMGDIFF = os.path.join(REPO, "Tools", "Debug", "imgdiff.ps1")
SHOT_DIR = os.path.join(REPO, "Build", "tmp", "watercolor_capture_scenario")
APP = "ToonApp"
READY_STREAK = 3      # consecutive OK replies before the checks start
TIMEOUT_RETRIES = 5   # resends of a command answered with ERR timeout
SETTLE_SECONDS = 0.5  # frames to let a setting reach the back buffer before capturing
SKY_ROWS = (0, 220)
FLOOR_ROWS = (470, 640)
DRY_STEPS = ["0.25", "0.5", "0.75", "1"]


class Pipe:
    """Line protocol of the debug pipe (same as Tools/Debug/pipe.ps1: one command line, one reply line)."""

    def __init__(self, name, timeout):
        path = r"\\.\pipe" + "\\" + name
        deadline = time.time() + timeout
        while True:
            try:
                self.f = open(path, "r+b", buffering=0)
                return
            except OSError:
                if time.time() > deadline:
                    raise
                time.sleep(1.0)

    def send(self, cmd):
        self.f.write((cmd + "\r\n").encode("utf-8"))
        buf = bytearray()
        while True:
            b = self.f.read(1)
            if not b:
                raise OSError("pipe closed")
            if b == b"\n":
                break
            buf += b
        return buf.decode("utf-8", "replace").rstrip("\r")

    def close(self):
        self.f.close()


def app_pids():
    out = subprocess.run(["tasklist", "/FI", f"IMAGENAME eq {APP}.exe", "/FO", "CSV", "/NH"],
                         capture_output=True, text=True).stdout
    return {int(row[1]) for row in csv.reader(io.StringIO(out)) if len(row) > 1 and row[1].isdigit()}


def launch(config, pipe_name):
    before = app_pids()
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", RUN_WSL,
                        "-App", APP, "-Configuration", config, "-Headless", "-Pipe", pipe_name],
                       capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError("run-wsl.ps1 failed: " + (r.stdout + r.stderr).strip()[:300])
    deadline = time.time() + 30
    while time.time() < deadline:
        new = app_pids() - before
        if new:
            return new
        time.sleep(0.5)
    raise RuntimeError(f"{APP}.exe did not start")


def stop(pids):
    for pid in sorted(pids):
        subprocess.run(["powershell.exe", "-NoProfile", "-Command", f"Stop-Process -Id {pid} -Force"],
                       capture_output=True)
        print(f"-- stopped pid {pid}")


def imgdiff(a, b, rows=None):
    """Returns (changedPx, pixels, line) of imgdiff.ps1 for a against b, optionally within rows [from, to)."""
    cmd = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", IMGDIFF, "-A", a, "-B", b]
    if rows:
        cmd += ["-RowFrom", str(rows[0]), "-RowTo", str(rows[1])]
    r = subprocess.run(cmd, capture_output=True, text=True)
    line = r.stdout.strip().splitlines()[0] if r.stdout.strip() else r.stderr.strip()
    m = re.search(r"changedPx=(\d+)\s+pixels=(\d+)", line)
    if not m:
        raise RuntimeError(f"imgdiff output not understood: {line}")
    return int(m.group(1)), int(m.group(2)), line


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    pipe_name = f"SasamiRenderer.WatercolorScenario.{os.getpid()}"
    shot_dir = os.path.join(SHOT_DIR, args.config)
    os.makedirs(shot_dir, exist_ok=True)
    started = set()
    pipe = None
    try:
        started = launch(args.config, pipe_name)
        print(f"-- launched {APP} {args.config} pid={sorted(started)} pipe={pipe_name}")
        pipe = Pipe(pipe_name, timeout=60)

        deadline = time.time() + args.ready_timeout
        reply = ""
        streak = 0
        while time.time() < deadline and streak < READY_STREAK:
            reply = pipe.send("app.ui hide")
            streak = streak + 1 if reply.startswith("OK") else 0
            if streak == 0:
                time.sleep(2.0)
        if not report(f"pipe ready ({READY_STREAK} x app.ui hide -> OK in a row)", streak >= READY_STREAK,
                      f"last reply: {reply}"):
            return 1

        def send(cmd):
            # Every command below is safe to run twice, so a timed-out one is resent.
            r = pipe.send(cmd)
            for attempt in range(1, TIMEOUT_RETRIES + 1):
                if r != "ERR timeout":
                    break
                print(f"-- {cmd}: ERR timeout, resend {attempt}/{TIMEOUT_RETRIES}")
                r = pipe.send(cmd)
            return r

        for cmd in ["camera.setTarget 0 1.5 -7.5", "camera.setYawPitch 0 0.15"]:
            r = send(cmd)
            report(cmd, r.startswith("OK"), f"got: {r}")

        def capture(name, setting):
            r = send(setting)
            if not r.startswith("OK"):
                raise RuntimeError(f"{setting} -> {r}")
            time.sleep(SETTLE_SECONDS)
            path = os.path.join(shot_dir, name + ".png")
            if os.path.exists(path):
                os.remove(path)
            r = send(f"debug.screenshot {path}")
            if not r.startswith("OK"):
                raise RuntimeError(f"debug.screenshot -> {r}")
            deadline = time.time() + 15
            status = "PENDING"
            while time.time() < deadline and status == "PENDING":
                time.sleep(0.1)
                status = send("debug.screenshot.status")
            if status.startswith("ERR") or status == "PENDING" or not os.path.exists(path):
                raise RuntimeError(f"screenshot {name}: {status}")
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
        stop(started)
    print(f"-- shots in {shot_dir}")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
