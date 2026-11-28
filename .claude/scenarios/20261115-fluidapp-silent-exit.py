"""Long idle runs of FluidApp to see whether it exits by itself (task 20261115-fluidapp-silent-exit).

Two trials, one launch each (FluidApp Release by default, headless, private debug pipe, Tools/Debug/run-wsl.ps1):
  wind   : fluid.fog on + render.fog froxel + fluid.windwave on + one permanent fluid.wind source (the 2026-11-15 and
           W-5 conditions), then no pipe command for --wind-seconds (the 11-15 exit came ~1 min after the last command),
  nowind : the same without the wind source and wind pressure, idle for --nowind-seconds.
During the idle time only tasklist is polled (every 2 s). Afterwards one `fluid.fog status` checks the pipe still
answers, the app is closed with Tools/Debug/close-app.ps1 and the `[Exit]` lines of <exe>.log (rewritten at every
launch) are read:
  - the process must still be alive at the end of the idle time (if not, the `[Exit]` lines are printed: they name
    where the exit came from, which is what the task asks for),
  - after close-app the first reason must be WM_CLOSE (the exit trail works for this app).
Refuses to run while another FluidApp.exe of the same configuration is running (they would share the log file).

  python -I .claude/scenarios/20261115-fluidapp-silent-exit.py --launch [--config Release] [--wind-seconds 300]
         [--nowind-seconds 180] [--only wind|nowind]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import csv
import io
import os
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RUN_WSL = os.path.join(REPO, "Tools", "Debug", "run-wsl.ps1")
CLOSE_APP = os.path.join(REPO, "Tools", "Debug", "close-app.ps1")
APP = "FluidApp"
READY_STREAK = 3
TIMEOUT_RETRIES = 5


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


def close(pids):
    for pid in sorted(pids):
        r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", CLOSE_APP,
                            "-ProcessId", str(pid)], capture_output=True, text=True)
        print(f"-- {r.stdout.strip() or r.stderr.strip()}")


def exit_lines(log_path):
    """[Exit] lines of the log (they are written while the app shuts down, so wait a little for them)."""
    lines = []
    deadline = time.time() + 15
    while time.time() < deadline:
        try:
            with open(log_path, encoding="utf-8", errors="replace") as f:
                lines = [l.rstrip() for l in f if "[Exit]" in l]
        except OSError:
            lines = []
        if any("main loop ended" in l for l in lines):
            break
        time.sleep(0.5)
    return lines


def run_trial(name, config, seconds, ready_timeout, report):
    pipe_name = f"SasamiRenderer.SilentExitScenario.{name}.{os.getpid()}"
    log_path = os.path.join(REPO, "Build", "bin", "x64", config, f"{APP}.exe.log")
    started = set()
    pipe = None
    try:
        started = launch(config, pipe_name)
        print(f"-- [{name}] launched {APP} {config} pid={sorted(started)} pipe={pipe_name}")
        pipe = Pipe(pipe_name, timeout=60)

        deadline = time.time() + ready_timeout
        reply = ""
        streak = 0
        while time.time() < deadline and streak < READY_STREAK:
            reply = pipe.send("app.ui hide")
            streak = streak + 1 if reply.startswith("OK") else 0
            if streak == 0:
                time.sleep(2.0)
        if not report(f"[{name}] pipe ready", streak >= READY_STREAK, f"last reply: {reply}"):
            return

        def send(cmd):
            r = pipe.send(cmd)
            for attempt in range(1, TIMEOUT_RETRIES + 1):
                if r != "ERR timeout":
                    break
                print(f"-- {cmd}: ERR timeout, resend {attempt}/{TIMEOUT_RETRIES}")
                r = pipe.send(cmd)
            return r

        setup = ["fluid.fog on", "render.fog froxel"]
        if name == "wind":
            setup += ["fluid.windwave on", "fluid.wind add -2 0.85 0 6 0 0 r=3"]
        for cmd in setup:
            r = send(cmd)
            report(f"[{name}] {cmd} -> OK", r.startswith("OK"), f"got: {r}")

        print(f"-- [{name}] idle {seconds} s (no pipe commands, tasklist every 2 s)")
        t0 = time.time()
        gone_at = None
        while time.time() - t0 < seconds:
            time.sleep(2.0)
            if not (app_pids() & started):
                gone_at = time.time() - t0
                break
        alive = gone_at is None
        report(f"[{name}] still running after {seconds} s idle", alive,
               f"process gone after {gone_at:.0f} s" if gone_at is not None else "")
        if not alive:
            for line in exit_lines(log_path):
                print(f"-- [{name}] log: {line}")
            started = set()
            return

        r = send("fluid.fog status")
        report(f"[{name}] pipe still answers (fluid.fog status -> OK)", r.startswith("OK"), f"got: {r}")
        pipe.close()
        pipe = None
        close(started)
        started = set()
        lines = exit_lines(log_path)
        for line in lines:
            print(f"-- [{name}] log: {line}")
        ended = [l for l in lines if "main loop ended" in l]
        report(f"[{name}] after close-app: first reason is WM_CLOSE",
               bool(ended) and 'first reason="WM_CLOSE' in ended[-1], f"got: {ended[-1] if ended else 'no line'}")
    finally:
        if pipe is not None:
            try:
                pipe.close()
            except OSError:
                pass
        if started:
            close(started)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--launch", action="store_true", help="start the app (without it nothing is checked)")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--wind-seconds", type=int, default=300)
    ap.add_argument("--nowind-seconds", type=int, default=180)
    ap.add_argument("--only", choices=["wind", "nowind"])
    ap.add_argument("--ready-timeout", type=int, default=90)
    args = ap.parse_args()

    failures = []

    def report(name, ok, detail=""):
        print(f"{'OK' if ok else 'NG'} {name}" + ("" if ok or not detail else f" ({detail})"))
        if not ok:
            failures.append(name)
        return ok

    if not args.launch:
        print("-- nothing to do without --launch")
        return 0
    exe = os.path.join(REPO, "Build", "bin", "x64", args.config, f"{APP}.exe")
    if not report(f"{APP}.exe ({args.config}) exists", os.path.exists(exe), exe):
        return 1
    if not report(f"no other {APP}.exe is running (they share {APP}.exe.log)", not app_pids(),
                  f"pids {sorted(app_pids())}"):
        return 1

    trials = [("wind", args.wind_seconds), ("nowind", args.nowind_seconds)]
    for name, seconds in trials:
        if args.only and name != args.only:
            continue
        try:
            run_trial(name, args.config, seconds, args.ready_timeout, report)
        except (OSError, RuntimeError) as e:
            report(f"[{name}] trial ran", False, str(e))

    print("PASS" if not failures else f"FAIL ({len(failures)} NG)")
    return 0 if not failures else 1


if __name__ == "__main__":
    sys.exit(main())
