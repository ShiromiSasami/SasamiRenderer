"""Scenario for the light.point debug command and the point-light cube shadow path (task 20260917-todo083).

Launches PBRApp Release (headless, private debug pipe) through Tools/Debug/run-wsl.ps1, hides the UI and checks:
  - `light.point clear` empties the list, invalid input (range=0, intensity=-1, color with a negative, a bad index,
    an unknown option) returns ERR and adds nothing,
  - add / set / list / remove replies (index < 4 -> shadow=1, index 4 -> shadow=0),
  - the cube shadow reaches the image: in the Sponza corridor (camera.setTarget -9 2 0, yaw 1.5708 pitch 0.05) one
    light at LIGHT_POS is shot as index 0 (shadowed) and as index 4 behind four intensity-0 dummies (not shadowed).
    The two shots must differ (changed>8) by more than SHADOW_FACTOR x the noise floor (two shots of the same state;
    the Fox keeps moving) and by at least MIN_SHADOW_PCT; the light itself must change the image (no light vs shadowed).
The app this script started is closed with Tools/Debug/close-app.ps1 at the end.

  python -I .claude/scenarios/20260917-todo083.py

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
IMGDIFF = os.path.join(REPO, "Tools", "Debug", "imgdiff.ps1")
SHOT_DIR = os.path.join(REPO, "Build", "tmp", "todo083_scenario")
APP = "PBRApp"
CONFIG = "Release"
READY_STREAK = 3
TIMEOUT_RETRIES = 5
SETTLE_SECONDS = 1.0
LIGHT_POS = "-6,1.2,0"
LIGHT_OPTS = "range=20 intensity=40 color=1,0.85,0.6"
SHADOW_FACTOR = 3.0
MIN_SHADOW_PCT = 0.5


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


def changed_over8_pct(a, b):
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", IMGDIFF,
                        "-A", a, "-B", b], capture_output=True, text=True)
    m = re.search(r"changed>8=([\d.]+)%", r.stdout)
    if not m:
        raise RuntimeError("imgdiff failed: " + (r.stdout + r.stderr).strip()[:300])
    return float(m.group(1)), r.stdout.strip()


def main():
    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    pipe_name = f"SasamiRenderer.Todo083Scenario.{os.getpid()}"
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

        def count():
            m = re.match(r"OK count=(\d+)", send("light.point list"))
            return int(m.group(1)) if m else -1

        # Every successful change re-submits the whole scene, and each re-submit allocates SRV descriptors that are
        # never freed (task 20261126-srv-heap-exhausted-resubmit); ~16 changes in one run exhausted the heap and the
        # device was removed. So the command checks and the shots share as few changes as possible (8).
        for cmd in ["camera.setTarget -9 2 0", "camera.setYawPitch 1.5708 0.05"]:
            r = send(cmd)
            report(cmd, r.startswith("OK"), f"got: {r}")

        def capture(name):
            time.sleep(SETTLE_SECONDS)
            path = os.path.join(SHOT_DIR, name + ".png")
            if os.path.exists(path):
                os.remove(path)
            # No resend on timeout: the first request is usually queued already and a resend returns
            # "ERR could not queue capture"; the status poll below tells whether it was written.
            r = pipe.send(f"debug.screenshot {path}")
            if r == "ERR timeout":
                print(f"-- debug.screenshot {name}: ERR timeout, waiting on debug.screenshot.status")
            elif not r.startswith("OK"):
                raise RuntimeError(f"debug.screenshot -> {r}")
            deadline = time.time() + 15
            status = "PENDING"
            while time.time() < deadline and status == "PENDING":
                time.sleep(0.1)
                status = send("debug.screenshot.status")
            if status.startswith("ERR") or status == "PENDING" or not os.path.exists(path):
                raise RuntimeError(f"screenshot {name}: {status}")
            return path

        def shadow_list():
            return re.findall(r"\[(\d+) pos=(\S+) [^\]]*intensity=(\S+) [^\]]*shadow=(\d)\]", send("light.point list"))

        # --- clear and rejected input (no change) ---
        r = send("light.point clear")
        report("clear -> OK count=0", r.startswith("OK") and r.endswith("count=0"), r)
        report("list after clear -> count=0", count() == 0)
        for cmd in ["light.point add 0 1 0 range=0", "light.point add 0 1 0 intensity=-1",
                    "light.point add 0 1 0 color=1,-1,1", "light.point add 0 1 0 bogus=1",
                    "light.point add 0 1", "light.point set 0 range=2", "light.point remove 0",
                    "light.point frobnicate"]:
            r = send(cmd)
            report(f"'{cmd}' -> ERR", r.startswith("ERR"), r)
        report("nothing added by the rejected commands", count() == 0)

        x, y, z = LIGHT_POS.split(",")
        none_png = capture("no_light")

        # --- four intensity-0 dummies take the shadowed slots, the test light lands at index 4 ---
        for i in range(4):
            r = send(f"light.point add {x} {y} {z} range=1 intensity=0 color=1,0.5,0.25")
            report(f"add dummy -> index {i} with the given values and shadow=1",
                   r.startswith(f"OK {i} pos={LIGHT_POS} ") and "range=1" in r and "intensity=0" in r
                   and "color=1,0.5,0.25" in r and r.endswith("shadow=1"), r)
        r = send(f"light.point add {x} {y} {z} {LIGHT_OPTS}")
        report("test light at index 4 behind 4 dummies (shadow=0)", r.startswith("OK 4 ") and r.endswith("shadow=0"), r)
        shadows = [(i, s) for i, _, _, s in shadow_list()]
        report("list of 5: index 0-3 shadow=1, index 4 shadow=0",
               shadows == [("0", "1"), ("1", "1"), ("2", "1"), ("3", "1"), ("4", "0")], str(shadows))
        no_shadow = capture("no_shadow")

        # --- set (dummy 0 stays at intensity 0, so the image is not affected) ---
        r = send("light.point set 0 at=4,5,6 range=7 intensity=0 color=0,1,0")
        report("set 0 -> new values",
               r.startswith("OK 0 pos=4,5,6") and "range=7" in r and "intensity=0" in r and "color=0,1,0" in r, r)
        r = send("light.point set 0 range=-1")
        report("set with range=-1 -> ERR and keeps range=7",
               r.startswith("ERR") and "range=7" in send("light.point list"), r)

        # --- remove 0 moves the test light into the shadowed slot 3 ---
        r = send("light.point remove 0")
        report("remove 0 -> OK removed=0 count=4", r == "OK removed=0 count=4", r)
        entries = shadow_list()
        report("test light is now index 3 with shadow=1",
               len(entries) == 4 and entries[3][0] == "3" and entries[3][1] == LIGHT_POS
               and entries[3][2] == "40" and entries[3][3] == "1", str(entries))
        shadow_a = capture("shadow_a")
        shadow_b = capture("shadow_b")

        r = send("light.point remove 9")
        report("remove 9 (out of range) -> ERR", r.startswith("ERR"), r)
        r = send("light.point clear")
        report("clear -> OK removed=4 count=0", r == "OK removed=4 count=0", r)

        noise, line = changed_over8_pct(shadow_a, shadow_b)
        print(f"-- noise floor (shadowed vs shadowed): {line}")
        lit, line = changed_over8_pct(none_png, shadow_a)
        print(f"-- no light vs shadowed: {line}")
        diff, line = changed_over8_pct(shadow_a, no_shadow)
        print(f"-- shadowed vs not shadowed: {line}")
        report(f"the light changes the image ({lit:.3f}% > {SHADOW_FACTOR} x noise {noise:.3f}%)",
               lit > SHADOW_FACTOR * noise and lit >= MIN_SHADOW_PCT)
        report(f"the cube shadow changes the image ({diff:.3f}% > {SHADOW_FACTOR} x noise {noise:.3f}%,"
               f" >= {MIN_SHADOW_PCT}%)", diff > SHADOW_FACTOR * noise and diff >= MIN_SHADOW_PCT)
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
