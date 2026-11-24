"""Scenario for gameplay.capsule (task 20261123-ragdoll-pbd-capsule-controller).

Launches CrowdApp (default Release, headless, private debug pipe) through Tools/Debug/run-wsl.ps1, waits until
the pipe answers OK three times in a row, then runs the capsule self-test and drives a capsule on CrowdApp's
ground (a 420 m box whose top face is y = 0, spanning x and z in [-210, 210]) and checks each reply string.
Every run starts a fresh process, so the command state (BVH, capsule) is the same each time. The app this
script started is closed at the end (Tools/Debug/close-app.ps1). Nothing is written to disk.

  python .claude/scenarios/20261123-ragdoll-pbd-capsule-controller.py [--config Release|Debug]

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
CLOSE_APP = os.path.join(REPO, "Tools", "Debug", "close-app.ps1")
APP = "CrowdApp"
READY_STREAK = 3      # consecutive OK replies before the checks start
TIMEOUT_RETRIES = 5   # resends of a command answered with ERR timeout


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


def field(reply, key):
    """Value of key=... in a reply ('' when missing)."""
    m = re.search(r"(?:^|\s)" + re.escape(key) + r"=(\S+)", reply)
    return m.group(1) if m else ""


def vec(reply, key):
    try:
        return [float(v) for v in field(reply, key).split(",")]
    except ValueError:
        return None


def num(reply, key):
    try:
        return float(field(reply, key))
    except ValueError:
        return None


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

    pipe_name = f"SasamiRenderer.CapsuleScenario.{os.getpid()}"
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
            reply = pipe.send("gameplay.capsule status")
            streak = streak + 1 if reply.startswith("OK") else 0
            if streak == 0:
                time.sleep(2.0)
        if not report(f"pipe ready ({READY_STREAK} x gameplay.capsule status -> OK in a row)",
                      streak >= READY_STREAK, f"last reply: {reply}"):
            return 1

        def send(cmd):
            # A timed-out command stays queued and still runs later; every command below is resent only
            # when the reply was ERR timeout, and none of them depends on running exactly once except move,
            # whose checks read absolute positions where it matters.
            r = pipe.send(cmd)
            for attempt in range(1, TIMEOUT_RETRIES + 1):
                if r != "ERR timeout":
                    break
                print(f"-- {cmd}: ERR timeout, resend {attempt}/{TIMEOUT_RETRIES}")
                r = pipe.send(cmd)
            return r

        def check(cmd, name, predicate):
            r = send(cmd)
            try:
                passed = bool(predicate(r))
            except (TypeError, IndexError):
                passed = False
            report(f"{cmd} -> {name}", passed, f"got: {r[:400]}")
            return r

        def near(a, b, tol):
            return a is not None and abs(a - b) <= tol

        st = check("gameplay.capsule selftest", "all checks pass",
                   lambda r: r.startswith("OK capsule selftest:")
                   and re.match(r"OK capsule selftest: (\d+)/\1 passed", r))
        print(f"-- {st.split(' | ')[0]}")

        check("gameplay.capsule move dir=1,0,0", "ERR spawn first (fresh process)", lambda r: r == "ERR spawn first")

        build = check("gameplay.capsule build", "ground triangles, top at y=0",
                      lambda r: r.startswith("OK") and num(r, "tris") >= 12
                      and near(vec(r, "hi")[1], 0.0, 1e-3) and near(vec(r, "hi")[0], 210.0, 0.5))
        print(f"-- build: tris={field(build, 'tris')} nodes={field(build, 'nodes')} buildMs={field(build, 'buildMs')}")

        check("gameplay.capsule spawn at=0,2,0 radius=0.5 height=0.8", "ERR height < 2*radius",
              lambda r: r == "ERR need height >= 2*radius and slope <= 89")
        check("gameplay.capsule spawn at=0,2,0", "spawned at 0,2,0",
              lambda r: r.startswith("OK") and "spawned=1" in r and vec(r, "pos") == [0.0, 2.0, 0.0])

        check("gameplay.capsule move dir=0,0,0 speed=0 seconds=1", "falls 2 m and lands on y=0",
              lambda r: r.startswith("OK") and near(vec(r, "pos")[1], 0.0, 0.02) and "grounded=1" in r)

        check("gameplay.capsule move dir=1,0,0 speed=3 seconds=1", "walks 3 m along +x on the ground",
              lambda r: r.startswith("OK") and near(vec(r, "moved")[0], 3.0, 0.05)
              and near(vec(r, "moved")[1], 0.0, 0.01) and near(vec(r, "moved")[2], 0.0, 0.01)
              and num(r, "airborne") == 0 and "grounded=1" in r)

        check("gameplay.capsule jump speed=5", "leaves the ground", lambda r: r.startswith("OK") and "grounded=0" in r)
        # Peak of a 5 m/s jump under 9.81 m/s^2: 1.27 m after 0.51 s.
        check("gameplay.capsule move dir=0,0,0 speed=0 seconds=0.5", "near the jump peak (y > 1.1)",
              lambda r: r.startswith("OK") and vec(r, "pos")[1] > 1.1 and num(r, "airborne") == 30)
        check("gameplay.capsule move dir=0,0,0 speed=0 seconds=1.5", "lands again on y=0",
              lambda r: r.startswith("OK") and near(vec(r, "pos")[1], 0.0, 0.02) and "grounded=1" in r)

        check("gameplay.capsule spawn at=300,2,0", "spawned off the ground box",
              lambda r: r.startswith("OK") and "spawned=1" in r)
        # Free fall for 1 s: 4.9 m (no ground under x=300).
        check("gameplay.capsule move dir=0,0,0 speed=0 seconds=1", "falls freely (y < -2.5, airborne)",
              lambda r: r.startswith("OK") and vec(r, "pos")[1] < -2.5 and "grounded=0" in r)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        for pid in sorted(started):
            r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", CLOSE_APP,
                                "-ProcessId", str(pid)], capture_output=True, text=True)
            print(f"-- {r.stdout.strip() or ('close pid ' + str(pid) + ' rc=' + str(r.returncode))}")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
