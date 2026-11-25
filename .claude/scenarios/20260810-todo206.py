"""Scenario for the heightfield water debug particles (task 20260810-todo206).

Static part (always): the pass, its shaders and the fluid.debugparticles command exist, the FluidApp Water tab has
the checkbox, and the Renderer inserts the pass after FluidSurface.

Run part (--launch): starts FluidApp (default Release, headless, private debug pipe) through Tools/Debug/run-wsl.ps1,
hides the UI and checks
  - fluid.debugparticles rejects size=0 / vrange=-1 / mode=foo and leaves the settings unchanged,
  - status reports cells = grid x * grid z and enabled=0 at boot,
  - two shots with the pass off differ little (baseline noise of the moving water),
  - turning the pass on changes clearly more pixels than that baseline,
  - mode=height and a splash (velocity mode) each change the image again,
  - off returns enabled=0.
The app this script started is closed at the end with Tools/Debug/close-app.ps1. The shots are deleted when every
check passed (kept under Build/tmp/fluid_debugparticles_scenario/ for a failed run, or always with --keep).

  python -I .claude/scenarios/20260810-todo206.py [--launch] [--config Release|Debug] [--keep]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import csv
import io
import os
import re
import shutil
import subprocess
import sys
import time

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
RUN_WSL = os.path.join(REPO, "Tools", "Debug", "run-wsl.ps1")
CLOSE_APP = os.path.join(REPO, "Tools", "Debug", "close-app.ps1")
IMGDIFF = os.path.join(REPO, "Tools", "Debug", "imgdiff.ps1")
SHOT_DIR = os.path.join(REPO, "Build", "tmp", "fluid_debugparticles_scenario")
APP = "FluidApp"
READY_STREAK = 3
TIMEOUT_RETRIES = 5
MIN_ON_SHARE = 0.01      # the particles must change at least 1% of the pixels by > 8 levels
MARGIN_OVER_NOISE = 5.0  # ... and at least this many times the off/off baseline


def read(rel):
    with open(os.path.join(REPO, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def exists(rel):
    return os.path.exists(os.path.join(REPO, rel))


def static_checks(report):
    report("pass sources exist", exists("Source/Renderer/Passes/Fluid/FluidDebugParticlesRenderPass.h") and
           exists("Source/Renderer/Passes/Fluid/FluidDebugParticlesRenderPass.cpp"))
    report("shaders exist", exists("Shaders/Fluid/FluidDebugParticles_VS.hlsl") and
           exists("Shaders/Fluid/FluidDebugParticles_PS.hlsl"))
    cmd = read("Samples/FluidApp/FluidWindCommands.cpp")
    report("fluid.debugparticles is registered", 'Register("fluid.debugparticles"' in cmd)
    report("fluid.debugparticles parses size/vrange/hrange/hscale/mode",
           '{"size", "vrange", "hrange", "hscale", "mode"}' in cmd)
    ui = read("Samples/FluidApp/FluidApp.cpp")
    report("Water tab has the debug particle checkbox", '"Debug particles (cells)"' in ui)
    seq = read("Source/Renderer/Runtime/RendererPassSequence.cpp")
    report("pass is inserted after FluidSurface",
           re.search(r"FluidDebugParticles.*?FluidSurface", seq, re.S) is not None)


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


def imgdiff(a, b):
    """Returns (share of pixels changed by > 8, line) of imgdiff.ps1 for a against b."""
    r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", IMGDIFF,
                        "-A", a, "-B", b], capture_output=True, text=True)
    line = r.stdout.strip().splitlines()[0] if r.stdout.strip() else r.stderr.strip()
    m = re.search(r"changed>8=([\d.]+)\s*%", line)
    if not m:
        raise RuntimeError(f"imgdiff output not understood: {line}")
    return float(m.group(1)) / 100.0, line


def parse_status(reply):
    return dict(re.findall(r"(\w+)=(\S+)", reply))


def run_app(config, ready_timeout, report):
    pipe_name = f"SasamiRenderer.FluidDebugParticlesScenario.{os.getpid()}"
    shot_dir = os.path.join(SHOT_DIR, config)
    os.makedirs(shot_dir, exist_ok=True)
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

        # The pass is created with the Fluid.Sim boot task, which may land after the pipe answers.
        deadline = time.time() + 30
        r = send("fluid.debugparticles status")
        while r.startswith("ERR") and time.time() < deadline:
            time.sleep(0.5)
            r = send("fluid.debugparticles status")
        st = parse_status(r)
        print(f"-- boot status: {r}")
        report("status at boot -> OK enabled=0", r.startswith("OK") and st.get("enabled") == "0", f"got: {r}")
        gx, gz = (st.get("grid", "0x0").split("x") + ["0"])[:2]
        report("status: cells = grid x * grid z (> 0)",
               int(st.get("cells", "0")) > 0 and int(st.get("cells", "0")) == int(gx) * int(gz), f"got: {r}")
        boot = st

        for bad in ("fluid.debugparticles size=0", "fluid.debugparticles vrange=-1",
                    "fluid.debugparticles hscale=abc", "fluid.debugparticles mode=foo",
                    "fluid.debugparticles on size=0"):
            r = send(bad)
            report(f"{bad} -> ERR", r.startswith("ERR"), f"got: {r}")
        r = send("fluid.debugparticles status")
        st = parse_status(r)
        report("rejected values left the settings unchanged (still off)",
               all(st.get(k) == boot.get(k) for k in ("enabled", "size", "vrange", "hscale", "mode")), f"got: {r}")

        off_a = capture("off_a")
        time.sleep(0.5)
        off_b = capture("off_b")
        noise, line = imgdiff(off_b, off_a)
        print(f"-- off vs off: {line}")

        r = send("fluid.debugparticles on mode=velocity size=0.3 vrange=1")
        st = parse_status(r)
        report("on mode=velocity -> OK enabled=1 mode=velocity",
               r.startswith("OK") and st.get("enabled") == "1" and st.get("mode") == "velocity", f"got: {r}")
        time.sleep(0.5)
        on_vel = capture("on_velocity")
        share, line = imgdiff(on_vel, off_b)
        print(f"-- off vs on: {line}")
        need = max(MIN_ON_SHARE, noise * MARGIN_OVER_NOISE)
        report(f"particles change the image (changed>8 {share:.2%} >= {need:.2%}; off/off {noise:.2%})",
               share >= need, line)

        # A render-node preset switch rebuilds the pass list; the enabled pass must come back with
        # FluidSurface. Checked while the water is still calm, so on vs off differs only by the particles.
        r = send("toon.apply all")
        report("toon.apply all (preset switch) -> OK", r.startswith("OK"), f"got: {r}")
        time.sleep(0.5)
        preset_on = capture("preset_on")
        r = send("fluid.debugparticles off")
        report("off after the preset switch -> OK enabled=0",
               r.startswith("OK") and parse_status(r).get("enabled") == "0", f"got: {r}")
        time.sleep(0.5)
        preset_off = capture("preset_off")
        share, line = imgdiff(preset_on, preset_off)
        print(f"-- after preset switch, on vs off: {line}")
        report(f"particles survive the preset switch (changed>8 {share:.2%} >= {need:.2%})", share >= need, line)
        r = send("toon.apply off")
        report("toon.apply off -> OK", r.startswith("OK"), f"got: {r}")
        r = send("fluid.debugparticles on")
        report("on again -> OK enabled=1", r.startswith("OK") and parse_status(r).get("enabled") == "1", f"got: {r}")
        time.sleep(0.5)
        on_vel = capture("on_velocity_after_preset")

        r = send("fluid.splash 0 0 1.5 2")
        report("fluid.splash 0 0 1.5 2 -> OK", r.startswith("OK"), f"got: {r}")
        time.sleep(0.3)
        splash = capture("on_velocity_splash")
        share, line = imgdiff(splash, on_vel)
        print(f"-- velocity calm vs splash: {line}")
        report(f"splash recolours the particles (changed>8 {share:.2%} > off/off {noise:.2%})", share > noise, line)

        r = send("fluid.debugparticles mode=height hrange=0.05")
        st = parse_status(r)
        report("mode=height -> OK mode=height", r.startswith("OK") and st.get("mode") == "height", f"got: {r}")
        time.sleep(0.3)
        height = capture("on_height")
        share, line = imgdiff(height, splash)
        print(f"-- velocity vs height: {line}")
        report(f"height mode changes the colours (changed>8 {share:.2%} > off/off {noise:.2%})", share > noise, line)

        r = send("fluid.debugparticles off mode=velocity hrange=0.1")
        st = parse_status(r)
        report("off -> OK enabled=0", r.startswith("OK") and st.get("enabled") == "0", f"got: {r}")
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        close(started)
    return shot_dir


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--launch", action="store_true", help="also start FluidApp and run the pipe checks")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    ap.add_argument("--keep", action="store_true", help="keep the screenshots even when every check passed")
    args = ap.parse_args()

    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    static_checks(report)
    if args.launch:
        shot_dir = run_app(args.config, args.ready_timeout, report)
        if ok and not args.keep:
            shutil.rmtree(shot_dir, ignore_errors=True)
            print(f"-- removed {shot_dir}")
        else:
            print(f"-- shots in {shot_dir}")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
