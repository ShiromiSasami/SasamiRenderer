"""Scenario for task 20261014-todo067: back-to-back scene.load must not hang the GPU.

Launches PBRApp Release (headless, private debug pipe) through Tools/Debug/run-wsl.ps1 and checks:
  - the default scene saves to a.scene, an instanced spline (scene.spline) is added, the result saves to b.scene,
  - scene.load b, a, b, a all return OK and the app answers `app.ui hide` after each one,
  - <exe>.log written since the launch has no "Present failed" (DEVICE_HUNG / device removed) line,
  - the app still renders afterwards (debug.screenshot is written).
The app this script started is closed with Tools/Debug/close-app.ps1 at the end.

  python -I .claude/scenarios/20261014-todo067.py

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import csv
import io
import os
import subprocess
import sys
import tempfile
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RUN_WSL = os.path.join(REPO, "Tools", "Debug", "run-wsl.ps1")
CLOSE_APP = os.path.join(REPO, "Tools", "Debug", "close-app.ps1")
APP = "PBRApp"
CONFIG = "Release"
EXE_LOG = os.path.join(REPO, "Build", "bin", "x64", CONFIG, f"{APP}.exe.log")
READY_STREAK = 3
TIMEOUT_RETRIES = 5
LOAD_ORDER = ["b", "a", "b", "a"]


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


def log_since(offset):
    if not os.path.exists(EXE_LOG):
        return ""
    with open(EXE_LOG, "rb") as f:
        size = os.path.getsize(EXE_LOG)
        f.seek(offset if offset <= size else 0)  # the app may truncate the log at start
        return f.read().decode("utf-8", "replace")


def main():
    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    pipe_name = f"SasamiRenderer.SceneLoadScenario.{os.getpid()}"
    started = set()
    pipe = None
    tmp = tempfile.mkdtemp(prefix="sceneload_")
    log_offset = os.path.getsize(EXE_LOG) if os.path.exists(EXE_LOG) else 0
    try:
        started = launch(pipe_name)
        print(f"-- launched {APP} {CONFIG} pid={sorted(started)} pipe={pipe_name}")
        pipe = Pipe(pipe_name, timeout=60)

        def wait_ready(seconds):
            deadline = time.time() + seconds
            reply = ""
            streak = 0
            while time.time() < deadline and streak < READY_STREAK:
                reply = pipe.send("app.ui hide")
                streak = streak + 1 if reply.startswith("OK") else 0
                if streak == 0:
                    time.sleep(2.0)
            return streak >= READY_STREAK, reply

        ready, reply = wait_ready(180)
        if not report(f"pipe ready ({READY_STREAK} x app.ui hide -> OK in a row)", ready, f"last reply: {reply}"):
            return 1

        def send(cmd):
            r = pipe.send(cmd)
            for attempt in range(1, TIMEOUT_RETRIES + 1):
                if r != "ERR timeout":
                    break
                print(f"-- {cmd}: ERR timeout, resend {attempt}/{TIMEOUT_RETRIES}")
                r = pipe.send(cmd)
            return r

        scenes = {k: os.path.join(tmp, f"{k}.scene") for k in ("a", "b")}
        r = send(f"scene.save {scenes['a']}")
        report("scene.save a.scene (default scene) -> OK", r.startswith("OK") and os.path.exists(scenes["a"]), r)
        r = send("scene.spline Models/Bunny.obj obj 1 -3 -3 3 3")
        report("scene.spline (instanced bunnies) -> OK", r.startswith("OK"), r)
        r = send(f"scene.save {scenes['b']}")
        report("scene.save b.scene (with the spline) -> OK", r.startswith("OK") and os.path.exists(scenes["b"]), r)

        for i, key in enumerate(LOAD_ORDER, 1):
            r = send(f"scene.load {scenes[key]}")
            report(f"load {i}: scene.load {key}.scene -> OK", r.startswith("OK"), r)
            ready, reply = wait_ready(60)
            report(f"load {i}: app answers afterwards", ready, f"last reply: {reply}")
            time.sleep(2.0)  # let a few frames present before the next load

        path = os.path.join(tmp, "after.png")
        status = pipe.send(f"debug.screenshot {path}")
        deadline = time.time() + 15
        while time.time() < deadline and not os.path.exists(path):
            time.sleep(0.2)
            status = send("debug.screenshot.status")
            if status.startswith("ERR"):
                break
        report("app still renders: debug.screenshot written", os.path.exists(path), status)

        log = log_since(log_offset)
        bad = [line for line in log.splitlines() if "Present failed" in line or "device removed" in line.lower()]
        report(f"{APP}.exe.log since launch has no Present failed / device removed line",
               bool(log) and not bad, bad[0] if bad else ("log empty" if not log else ""))
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        close(started)
        for name in os.listdir(tmp):
            os.remove(os.path.join(tmp, name))
        os.rmdir(tmp)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
