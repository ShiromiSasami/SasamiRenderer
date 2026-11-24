"""Scenario for `fluid.water` and the substep cap log (task verify-improve-fluid-water-wave-speed-command).

Static part (always): fluid.water is registered with speed/damping/status, FluidHeightfieldSim keeps the substep
statistics and writes the cap through Foundation::DebugLog (so it reaches <exe>.log).

Run part (--launch): starts FluidApp (default Release, headless, private debug pipe) through Tools/Debug/run-wsl.ps1,
hides the UI and checks
  - fluid.water rejects speed=0 / damping=2 and accepts speed=20 damping=0.995,
  - status at speed 20: substeps > 1, Courant <= 0.5 (the plan keeps every substep stable),
  - a splash at speed 20 changes the image (calm shot vs 0.3 s after the splash),
  - divergence: 3 s after the splash the image differs from the calm shot by > 8 levels in less than
    DIVERGED_SHARE of the pixels (a diverging wave update grows without bound and smears the whole pool;
    the heights are not read back, so this is judged from the image only),
  - fluid.bistro (a ~1.4 s synchronous load = one long frame) makes capHits >= 1 and totalTruncated > 0,
    and <exe>.log gains a "[FluidWater] substep cap" line.
The app this script started is stopped at the end (the pipe has no quit command).

  python -I .claude/scenarios/verify-improve-fluid-water-wave-speed-command.py [--launch] [--config Release|Debug]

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
SHOT_DIR = os.path.join(REPO, "Build", "tmp", "fluid_water_scenario")
APP = "FluidApp"
READY_STREAK = 3
TIMEOUT_RETRIES = 5
DIVERGED_SHARE = 0.5   # share of pixels changed by > 8 levels that counts as a diverged (smeared) pool
CAP_LOG = "[FluidWater] substep cap"


def read(rel):
    with open(os.path.join(REPO, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def static_checks(report):
    cmd = read("Samples/FluidApp/FluidWindCommands.cpp")
    report("fluid.water is registered", 'Register("fluid.water"' in cmd)
    report("fluid.water parses speed and damping", '{"speed", "damping"}' in cmd)
    report("fluid.water validates speed > 0 and damping in [0, 1]",
           "ERR speed must be > 0" in cmd and "ERR damping must be in [0, 1]" in cmd)
    report("fluid.water status prints substeps / courant / capHits / totalTruncated",
           all(k in cmd for k in ('" substeps="', '" courant="', '" capHits="', '" totalTruncated="')))
    hdr = read("Source/Renderer/Fluid/FluidHeightfieldSim.h")
    report("FluidHeightfieldSim exposes SubstepStats", "struct SubstepStats" in hdr and "GetSubstepStats()" in hdr)
    src = read("Source/Renderer/Fluid/FluidHeightfieldSim.cpp")
    m = re.search(r"\"\[FluidWater\] substep cap.*?Foundation::DebugLog\(msg\)", src, re.S)
    report("substep cap message is written through Foundation::DebugLog", m is not None and len(m.group(0)) < 600)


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


def imgdiff(a, b):
    """Returns (changedPx, share of pixels changed by > 8, line) of imgdiff.ps1 for a against b."""
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", IMGDIFF,
                        "-A", a, "-B", b], capture_output=True, text=True)
    line = r.stdout.strip().splitlines()[0] if r.stdout.strip() else r.stderr.strip()
    m = re.search(r"changed>8=([\d.]+)\s*%.*changedPx=(\d+)", line)
    if not m:
        raise RuntimeError(f"imgdiff output not understood: {line}")
    return int(m.group(2)), float(m.group(1)) / 100.0, line


def parse_status(reply):
    return dict(re.findall(r"(\w+)=(\S+)", reply))


def run_app(config, ready_timeout, report):
    pipe_name = f"SasamiRenderer.FluidWaterScenario.{os.getpid()}"
    shot_dir = os.path.join(SHOT_DIR, config)
    os.makedirs(shot_dir, exist_ok=True)
    log_path = os.path.join(REPO, "Build", "bin", "x64", config, f"{APP}.exe.log")
    started = set()
    pipe = None
    try:
        started = launch(config, pipe_name)
        print(f"-- launched {APP} {config} pid={sorted(started)} pipe={pipe_name}")
        pipe = Pipe(pipe_name, timeout=60)

        deadline = time.time() + ready_timeout
        reply = ""
        streak = 0
        while time.time() < deadline and streak < READY_STREAK:
            reply = pipe.send("app.ui hide")
            streak = streak + 1 if reply.startswith("OK") else 0
            if streak == 0:
                time.sleep(2.0)
        if not report(f"pipe ready ({READY_STREAK} x app.ui hide -> OK in a row)", streak >= READY_STREAK,
                      f"last reply: {reply}"):
            return

        def send(cmd):
            r = pipe.send(cmd)
            for attempt in range(1, TIMEOUT_RETRIES + 1):
                if r != "ERR timeout":
                    break
                print(f"-- {cmd}: ERR timeout, resend {attempt}/{TIMEOUT_RETRIES}")
                r = pipe.send(cmd)
            return r

        def capture(name):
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
            return path

        for bad in ("fluid.water speed=0", "fluid.water damping=2", "fluid.water speed=abc"):
            r = send(bad)
            report(f"{bad} -> ERR", r.startswith("ERR"), f"got: {r}")

        r = send("fluid.water speed=20 damping=0.995")
        st = parse_status(r)
        report("fluid.water speed=20 damping=0.995 -> OK speed=20", r.startswith("OK") and
               abs(float(st.get("speed", "0")) - 20.0) < 1e-3, f"got: {r}")
        time.sleep(1.0)   # let a few frames plan with the new speed
        log_size = os.path.getsize(log_path) if os.path.exists(log_path) else 0

        r = send("fluid.water status")
        st = parse_status(r)
        print(f"-- status at speed 20: {r}")
        report("status: sim=on", st.get("sim") == "on", f"got: {r}")
        report("status: substeps > 1 at speed 20", int(st.get("substeps", "0")) > 1, f"got: {r}")
        courant = float(st.get("courant", "nan"))
        report(f"status: courant <= 0.5 ({courant})", courant <= 0.5 + 1e-4, f"got: {r}")

        calm = capture("calm")
        r = send("fluid.splash 0 0 1.5 2")
        report("fluid.splash 0 0 1.5 2 -> OK", r.startswith("OK"), f"got: {r}")
        time.sleep(0.3)
        early = capture("splash_0.3s")
        time.sleep(3.0)
        late = capture("splash_3s")

        changed, share, line = imgdiff(early, calm)
        print(f"-- calm vs 0.3 s: {line}")
        report("splash at speed 20 changes the image", changed > 0, line)
        changed, share, line = imgdiff(late, calm)
        print(f"-- calm vs 3 s: {line}")
        report(f"3 s after the splash: changed>8 share {share:.1%} < {DIVERGED_SHARE:.0%} (not diverged)",
               share < DIVERGED_SHARE, line)
        r = send("fluid.water status")
        report("status after the splash has no nan/inf", "nan" not in r.lower() and "inf" not in r.lower(),
               f"got: {r}")

        before = parse_status(send("fluid.water status"))
        r = send("fluid.bistro")
        report("fluid.bistro -> OK", r.startswith("OK"), f"got: {r}")
        # The long frame (the load plus the uploads that follow it, ~6 s seen) is measured by the frame after it,
        # so poll until the sim has stepped it.
        deadline = time.time() + 30
        while True:
            r = send("fluid.water status")
            after = parse_status(r)
            if int(after.get("capHits", "0")) > int(before.get("capHits", "0")) or time.time() > deadline:
                break
            time.sleep(0.5)
        print(f"-- status after fluid.bistro: {r}")
        report("capHits grew after the fluid.bistro hitch",
               int(after.get("capHits", "0")) > int(before.get("capHits", "0")), f"before {before} after {r}")
        report("totalTruncated > 0", float(after.get("totalTruncated", "0")) > 0.0, f"got: {r}")

        found = False
        deadline = time.time() + 5
        while time.time() < deadline and not found:
            if os.path.exists(log_path):
                size = os.path.getsize(log_path)
                with open(log_path, "rb") as f:
                    f.seek(log_size if size >= log_size else 0)
                    found = CAP_LOG.encode() in f.read()
            if not found:
                time.sleep(0.5)
        report(f'{APP}.exe.log gained "{CAP_LOG}"', found, log_path)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        stop(started)
    print(f"-- shots in {shot_dir}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--launch", action="store_true", help="also start FluidApp and run the pipe checks")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    static_checks(report)
    if args.launch:
        run_app(args.config, args.ready_timeout, report)
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
