"""Scenario for the smoke / wind run-time link (task 20261108-wind-smoke-runtime).

Checks:
  - --build: FluidApp builds with build-app.ps1 (--config Release|Debug).
  - --launch: FluidApp (headless, private pipe):
      voxel.wind.fx selftest -> OK with outsideVel= (CPU: a particle outside the grid box lives on in the
        outside wind plus a run-time source; without it the particle escapes);
      voxel.wind.overlay on mode=project (source=stream, the default) wind=10,0,0, smoke on;
      status without any `volume` command -> volume=1 dims= (the volume look is the default);
      fluid.wind add (permanent source), gpu 1 -> the smoke stream in status shows keepOutside=1 sources=1
        and readAlive > 0, no gpuErr;
      fluid.wind clear -> sources=0; fluid.wind add with nan velocity / inf radius -> ERR;
      surface 1 turns the default volume off (status surface=1, no volume=1); gpu 0, off; closes through WM_CLOSE, exe.log has an [Exit] line.

  python -I .claude/scenarios/wind-smoke-runtime.py [--build] [--launch] [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass. Nothing is written outside Build/tmp.
"""
import argparse
import os
import re
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "FluidApp"


def wait_status(pipe, pred, seconds):
    reply = ""
    deadline = time.time() + seconds
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "voxel.wind.fx status")
        if pred(reply):
            return True, reply
        time.sleep(0.5)
    return False, reply


def smoke_stream(reply):
    """The first GPU stream block [queued=... sources=N] (smoke is the first stream)."""
    m = re.search(r"\[queued=[^\]]*\]", reply)
    return m.group(0) if m else ""


def read_alive(block):
    m = re.search(r"readAlive=(\d+)", block)
    return int(m.group(1)) if m else 0


def check_launch(rep, config, ready_timeout):
    pipe_name = f"SasamiRenderer.WindSmokeRuntime.{os.getpid()}"
    exe = lib.exe_path(APP, config)
    applog = lib.exe_log_path(APP, config)
    start = time.time()
    pipe = None
    try:
        lib.launch(APP, config, pipe_name)
        pipe = lib.Pipe(pipe_name, timeout=60)
        ready, reply = lib.wait_ready(pipe, "voxel.wind.overlay status", ready_timeout)
        if not rep.report("pipe ready (voxel.wind.overlay status -> OK)", ready, f"last reply: {reply}"):
            return
        ok = lambda r: r.startswith("OK")  # noqa: E731
        lib.check(pipe, rep, "voxel.wind.fx selftest", "OK ... outsideVel=",
                  lambda r: r.startswith("OK") and " outsideVel=" in r)
        lib.check(pipe, rep, "voxel.wind.overlay on mode=project wind=10,0,0", "OK", ok)
        reply = ""
        deadline = time.time() + ready_timeout
        while time.time() < deadline:
            reply = lib.send_retry(pipe, "voxel.wind.fx smoke on")
            if not reply.startswith("ERR the wind field is still being built"):
                break
            time.sleep(1.0)
        rep.report("voxel.wind.fx smoke on -> OK (after the field is built)", ok(reply), f"last reply: {reply}")
        passed, reply = wait_status(pipe, lambda r: " volume=1 dims=" in r, 10)
        rep.report("status -> volume=1 dims= without a volume command (default on)", passed,
                   f"last reply: {reply[:300]}")
        lib.check(pipe, rep, "fluid.wind add 0 2 0 0 0 5 r=6 life=0", "OK", ok)
        lib.check(pipe, rep, "voxel.wind.fx gpu 1", "OK gpu=1", lambda r: r.startswith("OK gpu=1"))
        passed, reply = wait_status(
            pipe, lambda r: "gpuErr=" not in r and "keepOutside=1 sources=1" in smoke_stream(r)
            and read_alive(smoke_stream(r)) > 0, 10)
        rep.report("status -> smoke stream keepOutside=1 sources=1 readAlive>0, no gpuErr", passed,
                   f"last reply: {reply[:400]}")
        lib.check(pipe, rep, "fluid.wind clear", "OK", ok)
        passed, reply = wait_status(pipe, lambda r: "sources=0]" in smoke_stream(r), 5)
        rep.report("status after fluid.wind clear -> sources=0", passed, f"last reply: {reply[:400]}")
        lib.check(pipe, rep, "fluid.wind add 0 2 0 nan 0 0", "ERR (non-finite velocity)", lambda r: r.startswith("ERR"))
        lib.check(pipe, rep, "fluid.wind add 0 2 0 0 0 5 r=inf", "ERR (non-finite radius)", lambda r: r.startswith("ERR"))
        lib.check(pipe, rep, "voxel.wind.fx surface 1", "OK surface=1", lambda r: r == "OK surface=1")
        passed, reply = wait_status(pipe, lambda r: " surface=1 tris=" in r and " volume=1 " not in r, 10)
        rep.report("status after surface 1 -> surface=1, volume off", passed, f"last reply: {reply[:400]}")
        lib.check(pipe, rep, "voxel.wind.fx surface 0", "OK surface=0", lambda r: r == "OK surface=0")
        lib.check(pipe, rep, "voxel.wind.fx gpu 0", "OK gpu=0", lambda r: r == "OK gpu=0")
        lib.check(pipe, rep, "voxel.wind.fx off", "OK fx=off", lambda r: r == "OK fx=off")
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        rep.report("launch checks ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close_exe_checked(rep, APP, exe)
    fresh = os.path.isfile(applog) and os.path.getmtime(applog) >= start - 1.0
    text = lib.log_since(applog, 0) if fresh else ""
    rep.report(f"{APP} exe.log of this run has an [Exit] line", "[Exit]" in text, f"log={applog}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--launch", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        proc, errors, exists = lib.build_app(APP, args.config)
        rep.report(f"build {APP} {args.config}", proc.returncode == 0 and not errors and exists,
                   f"exit={proc.returncode} errors={errors[:3]} log={exists}")
    if args.launch:
        check_launch(rep, args.config, args.ready_timeout)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
