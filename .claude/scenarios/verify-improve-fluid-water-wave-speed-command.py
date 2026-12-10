"""Scenario for `fluid.water` and the substep cap log (task verify-improve-fluid-water-wave-speed-command).

Static part (always): fluid.water is registered with speed/damping/status, FluidHeightfieldSim keeps the substep
statistics and writes the cap through Common::Logging::DebugLog (so it reaches <exe>.log).

Run part (--launch): starts FluidApp (default Release, headless, private debug pipe) through Source/NativeTools/Debug/run-wsl.ps1,
hides the UI and checks
  - fluid.water rejects speed=0 / damping=2 and accepts speed=20 damping=0.995,
  - status at speed 20: substeps > 1, Courant <= 0.5 (the plan keeps every substep stable),
  - a splash at speed 20 changes the image (calm shot vs 0.3 s after the splash),
  - divergence: 3 s after the splash the image differs from the calm shot by > 8 levels in less than
    DIVERGED_SHARE of the pixels (a diverging wave update grows without bound and smears the whole pool;
    the heights are not read back, so this is judged from the image only),
  - fluid.bistro (a ~1.4 s synchronous load = one long frame) makes capHits >= 1 and totalTruncated > 0,
    and <exe>.log gains a "[FluidWater] substep cap" line.
The app this script started is closed at the end (close-app.ps1; the pipe has no quit command).

  python -I .claude/scenarios/verify-improve-fluid-water-wave-speed-command.py [--launch] [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

REPO = lib.REPO
SHOT_DIR = os.path.join(REPO, "Build", "tmp", "fluid_water_scenario")
APP = "FluidApp"
DIVERGED_SHARE = 0.5   # share of pixels changed by > 8 levels that counts as a diverged (smeared) pool
CAP_LOG = "[FluidWater] substep cap"


def read(rel):
    with open(os.path.join(REPO, rel), encoding="utf-8", errors="replace") as f:
        return f.read()


def static_checks(report):
    cmd = read("Source/Application/Debug/RemoteControl/FluidWindCommands.cpp")
    report("fluid.water is registered", 'Register("fluid.water"' in cmd)
    report("fluid.water parses speed and damping", '{"speed", "damping"' in cmd)
    report("fluid.water validates speed > 0 and damping in [0, 1]",
           "ERR speed must be > 0" in cmd and "ERR damping must be in [0, 1]" in cmd)
    report("fluid.water status prints substeps / courant / capHits / totalTruncated",
           all(k in cmd for k in ('" substeps="', '" courant="', '" capHits="', '" totalTruncated="')))
    hdr = read("Source/Renderer/Fluid/FluidHeightfieldSim.h")
    report("FluidHeightfieldSim exposes SubstepStats", "struct SubstepStats" in hdr and "GetSubstepStats()" in hdr)
    src = read("Source/Renderer/Fluid/FluidHeightfieldSim.cpp")
    m = re.search(r"\"\[FluidWater\] substep cap.*?Common::Logging::DebugLog\(msg\)", src, re.S)
    report("substep cap message is written through Common::Logging::DebugLog", m is not None and len(m.group(0)) < 600)


def imgdiff(a, b):
    """Returns (changedPx, share of pixels changed by > 8, line) of imgdiff.ps1 for a against b."""
    percent, changed, out = lib.imgdiff(a, b)
    line = out.strip().splitlines()[0] if out.strip() else ""
    if percent is None or changed is None:
        raise RuntimeError(f"imgdiff output not understood: {line}")
    return changed, percent / 100.0, line


parse_status = lib.parse_status


def run_app(config, ready_timeout, report):
    pipe_name = f"SasamiRenderer.FluidWaterScenario.{os.getpid()}"
    shot_dir = os.path.join(SHOT_DIR, config)
    os.makedirs(shot_dir, exist_ok=True)
    log_path = lib.exe_log_path(APP, config)
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, config, pipe_name)
        print(f"-- launched {APP} {config} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)

        ready, reply = lib.wait_ready(pipe, "app.ui hide", ready_timeout)
        if not report(f"pipe ready ({lib.READY_STREAK} x app.ui hide -> OK in a row)", ready,
                      f"last reply: {reply}"):
            return

        def send(cmd):
            return lib.send_retry(pipe, cmd)

        def capture(name):
            return lib.capture(pipe, os.path.join(shot_dir, name + ".png"))

        for bad in ("fluid.water speed=0", "fluid.water damping=2", "fluid.water speed=abc"):
            r = send(bad)
            report(f"{bad} -> ERR", r.startswith("ERR"), f"got: {r}")

        r = send("fluid.water speed=20 damping=0.995")
        st = parse_status(r)
        report("fluid.water speed=20 damping=0.995 -> OK speed=20", r.startswith("OK") and
               abs(float(st.get("speed", "0")) - 20.0) < 1e-3, f"got: {r}")
        time.sleep(1.0)   # let a few frames plan with the new speed
        log_size = lib.log_size(log_path)

        # The status describes the last update only, and an update with dt=0 plans 1 substep (seen 2 of 3 runs on
        # 2026-12-10), so read it again until the last update had a frame time.
        deadline = time.time() + 5
        while True:
            r = send("fluid.water status")
            st = parse_status(r)
            if float(st.get("dt", "0")) > 0.0 or time.time() > deadline:
                break
            time.sleep(0.1)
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
            found = CAP_LOG in lib.log_since(log_path, log_size)
            if not found:
                time.sleep(0.5)
        report(f'{APP}.exe.log gained "{CAP_LOG}"', found, log_path)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(started)
    print(f"-- shots in {shot_dir}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--launch", action="store_true", help="also start FluidApp and run the pipe checks")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    static_checks(rep.report)
    if args.launch:
        run_app(args.config, args.ready_timeout, rep.report)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
