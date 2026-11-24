"""Scenario for anim.character (task verify-improve-anim-character-scenario).

Launches PBRApp (default Release, headless, private debug pipe) through Tools/Debug/run-wsl.ps1, waits until
the pipe answers OK three times in a row (Debug answers ERR timeout for a while after boot); a
command answered with ERR timeout is resent, sends anim.character commands
and checks each reply string. Screenshots of the Fox with the animator on / off go to
Build/tmp/anim_character_scenario/<Release|Debug|attach>/ for a person to look at (not judged here). The app this script started
is stopped at the end.

  python .claude/scenarios/verify-improve-anim-character-scenario.py [--config Release|Debug]
         [--attach [--pipe NAME]]   (use an app that is already running instead of launching one)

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
SHOT_DIR = os.path.join(REPO, "Build", "tmp", "anim_character_scenario")
APP = "PBRApp"
FOX_POS = "pos=1.200,0.000,0.300"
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


def screenshot(pipe, path):
    reply = pipe.send(f"debug.screenshot {path}")
    if not reply.startswith("OK"):
        return reply
    deadline = time.time() + 15
    while time.time() < deadline:
        time.sleep(0.1)
        status = pipe.send("debug.screenshot.status")
        if status != "PENDING":
            return status
    return "TIMEOUT"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--attach", action="store_true", help="use a running app instead of launching one")
    ap.add_argument("--pipe", default=None, help="debug pipe name (default: private name when launching, "
                                                 "SasamiRenderer.Debug with --attach)")
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    pipe_name = args.pipe or ("SasamiRenderer.Debug" if args.attach else f"SasamiRenderer.AnimScenario.{os.getpid()}")
    started = set()
    pipe = None
    try:
        if not args.attach:
            started = launch(args.config, pipe_name)
            print(f"-- launched {APP} {args.config} pid={sorted(started)} pipe={pipe_name}")
        pipe = Pipe(pipe_name, timeout=60)

        # Debug answers ERR timeout for a while after boot, and OK and ERR timeout still alternate for a while
        # after the first OK (LEARNINGS.md): wait for READY_STREAK OKs in a row.
        deadline = time.time() + args.ready_timeout
        reply = ""
        streak = 0
        while time.time() < deadline and streak < READY_STREAK:
            reply = pipe.send("anim.character status")
            streak = streak + 1 if reply.startswith("OK") else 0
            if streak == 0:
                time.sleep(2.0)
        if not report(f"pipe ready ({READY_STREAK} x anim.character status -> OK in a row)",
                      streak >= READY_STREAK, f"last reply: {reply}"):
            return 1

        def send(cmd):
            # A timed-out command stays queued and still runs later (DebugCommandQueue.cpp), so only resend
            # commands that are safe to run twice (every command below is).
            r = pipe.send(cmd)
            for attempt in range(1, TIMEOUT_RETRIES + 1):
                if r != "ERR timeout":
                    break
                print(f"-- {cmd}: ERR timeout, resend {attempt}/{TIMEOUT_RETRIES}")
                r = pipe.send(cmd)
            return r

        def check(cmd, name, predicate, expect):
            r = send(cmd)
            report(f"{cmd} -> {name}", predicate(r), f"expected {expect}, got: {r}")
            return r

        # A running app (--attach) may have the animator on already; off is a no-op otherwise.
        check("anim.character off", "OK off", lambda r: r == "OK off", "'OK off'")
        check("anim.character status", "animator=0 clips=3",
              lambda r: r.startswith("OK") and "animator=0 clips=3" in r, "'animator=0 clips=3'")

        on = check("anim.character on clip=2 rootmotion=0", "state=Run, Fox position",
                   lambda r: r.startswith("OK") and "state=Run" in r and FOX_POS in r, f"'state=Run' and '{FOX_POS}'")
        time.sleep(3.0)
        later = send("anim.character status")
        m = re.search(r"time=([0-9.]+)", later)
        report("status after 3 s -> time advanced", bool(m) and float(m.group(1)) > 0.0, f"time=0 expected >0, got: {later}")
        report("status after 3 s -> pos unchanged (rootmotion=0)", FOX_POS in later, f"'{FOX_POS}', got: {later}")

        check("anim.character on clip=2 drive=0", "drive=0", lambda r: r.startswith("OK") and " drive=0" in r, "' drive=0'")
        check("anim.character on clip=2 drive=2", "ERR drive", lambda r: r == "ERR drive must be 0 or 1",
              "'ERR drive must be 0 or 1'")
        check("anim.character on clip=0", "state=Survey", lambda r: r.startswith("OK") and "state=Survey" in r, "'state=Survey'")
        check("anim.character on clip=walk", "state=Walk", lambda r: r.startswith("OK") and "state=Walk" in r, "'state=Walk'")
        check("anim.character on clip=nosuch", "ERR clip not found",
              lambda r: r.startswith("ERR clip not found"), "'ERR clip not found: nosuch'")

        # Screenshots for a person to judge (the Fox sits behind pillars; this camera sees it, LEARNINGS.md).
        shot_dir = os.path.join(SHOT_DIR, "attach" if args.attach else args.config)
        os.makedirs(shot_dir, exist_ok=True)
        send("camera.setTarget 1.2 3.4 -1.6")
        send("camera.setYawPitch 0 1.0")
        send("anim.character on clip=2 rootmotion=0")
        time.sleep(1.0)
        shot_on = screenshot(pipe, os.path.join(shot_dir, "on.png"))
        print(f"-- screenshot on: {shot_on}")

        check("anim.character off", "OK off", lambda r: r == "OK off", "'OK off'")
        check("anim.character status", "animator=0 after off",
              lambda r: r.startswith("OK") and "animator=0" in r, "'animator=0'")
        time.sleep(1.0)
        shot_off = screenshot(pipe, os.path.join(shot_dir, "off.png"))
        print(f"-- screenshot off: {shot_off}")
        report("screenshots written", shot_on.startswith("OK") and shot_off.startswith("OK"),
               f"on: {shot_on} / off: {shot_off}")
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        for pid in sorted(started):
            subprocess.run(["taskkill", "/PID", str(pid), "/F"], capture_output=True)
            print(f"-- stopped pid {pid}")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
