"""Scenario for GPU-metered auto exposure (task 20261102-todo228).

Launches PBRApp Release (headless, private debug pipe) through Tools/Debug/run-wsl.ps1, hides the UI, looks down the
dark Sponza corridor (camera.setTarget 0 3 3, yaw 1.2 pitch 0.15, sun light.dir 40 57) and checks:
  - `render.exposure auto off` -> auto=0 and exposure == manual (the old path),
  - `render.exposure auto on` -> after a few frames reads > 0, avgLum > 0 and exposure > manual (the corridor is dark),
  - mean luma of the back buffer with auto on is at least MIN_LUMA_GAIN x the auto-off shot,
  - comp=1 doubles the target exposure (ratio within RATIO_TOL of 2),
  - invalid settings (min > max, key=0) return ERR,
  - `render.exposure auto off` puts exposure back to manual.
The app this script started is closed with Tools/Debug/close-app.ps1 at the end.

  python -I .claude/scenarios/20261102-todo228.py

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import csv
import io
import os
import re
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RUN_WSL = os.path.join(REPO, "Tools", "Debug", "run-wsl.ps1")
CLOSE_APP = os.path.join(REPO, "Tools", "Debug", "close-app.ps1")
SHOT_DIR = os.path.join(REPO, "Build", "tmp", "todo228_scenario")
APP = "PBRApp"
CONFIG = "Release"
READY_STREAK = 3
TIMEOUT_RETRIES = 5
ADAPT_SECONDS = 3.0
# Measured 2026-11-25: manual 3.5 -> auto ~73 raised the mean sRGB luma 12.8 -> 137 (10.7x). The bound is kept low
# because the tone map compresses highlights and the gain depends on the view.
MIN_LUMA_GAIN = 1.1
RATIO_TOL = 0.25

MEAN_LUMA_PS = r"""
Add-Type -ReferencedAssemblies System.Drawing -TypeDefinition @'
using System; using System.Drawing; using System.Drawing.Imaging; using System.Runtime.InteropServices;
public static class Luma {
  public static double Mean(string path) {
    using (var bmp = new Bitmap(path)) {
      var r = new Rectangle(0, 0, bmp.Width, bmp.Height);
      var d = bmp.LockBits(r, ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
      var buf = new byte[d.Stride * d.Height]; Marshal.Copy(d.Scan0, buf, 0, buf.Length); bmp.UnlockBits(d);
      double sum = 0; long n = 0;
      for (int y = 0; y < d.Height; ++y) for (int x = 0; x < d.Width; ++x) {
        int i = y * d.Stride + x * 4;
        sum += 0.2126 * buf[i + 2] + 0.7152 * buf[i + 1] + 0.0722 * buf[i]; ++n;
      }
      return sum / n;
    }
  }
}
'@
foreach ($p in $args) { '{0:F3}' -f [Luma]::Mean($p) }
"""


class Pipe:
    """Line protocol of the debug pipe (one command line, one reply line)."""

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


def launch(pipe_name):
    before = app_pids()
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", RUN_WSL,
                        "-App", APP, "-Configuration", CONFIG, "-Headless", "-Pipe", pipe_name],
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


def close(pids):
    for pid in sorted(pids):
        r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", CLOSE_APP,
                            "-ProcessId", str(pid)], capture_output=True, text=True)
        print(f"-- {r.stdout.strip() or r.stderr.strip()}")


def mean_luma(paths):
    script = os.path.join(SHOT_DIR, "mean_luma.ps1")
    with open(script, "w", encoding="utf-8") as f:
        f.write(MEAN_LUMA_PS)
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script] + paths,
                       capture_output=True, text=True)
    values = [float(v) for v in r.stdout.split()]
    if len(values) != len(paths):
        raise RuntimeError("mean luma failed: " + (r.stdout + r.stderr).strip()[:300])
    return values


def fields(reply):
    return {k: v for k, v in re.findall(r"(\w+)=(\S+)", reply)}


def main():
    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    pipe_name = f"SasamiRenderer.Todo228Scenario.{os.getpid()}"
    os.makedirs(SHOT_DIR, exist_ok=True)
    started = set()
    pipe = None
    try:
        started = launch(pipe_name)
        print(f"-- launched {APP} {CONFIG} pid={sorted(started)} pipe={pipe_name}")
        pipe = Pipe(pipe_name, timeout=60)

        deadline = time.time() + 180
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
            r = pipe.send(cmd)
            for attempt in range(1, TIMEOUT_RETRIES + 1):
                if r != "ERR timeout":
                    break
                print(f"-- {cmd}: ERR timeout, resend {attempt}/{TIMEOUT_RETRIES}")
                r = pipe.send(cmd)
            return r

        for cmd in ["camera.setTarget 0 3 3", "camera.setYawPitch 1.2 0.15", "light.dir 40 57"]:
            r = send(cmd)
            report(cmd, r.startswith("OK"), f"got: {r}")

        def capture(name):
            path = os.path.join(SHOT_DIR, name + ".png")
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
            return path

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
        close(started)
    print(f"-- shots in {SHOT_DIR}")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
