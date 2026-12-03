"""Long idle runs of FluidApp to see whether it exits by itself (task 20261115-fluidapp-silent-exit).

Two trials, one launch each (FluidApp Release by default, headless, private debug pipe, Source/NativeTools/Debug/run-wsl.ps1):
  wind   : fluid.fog on + render.fog froxel + fluid.windwave on + one permanent fluid.wind source (the 2026-11-15 and
           W-5 conditions), then no pipe command for --wind-seconds (the 11-15 exit came ~1 min after the last command),
  nowind : the same without the wind source and wind pressure, idle for --nowind-seconds.
During the idle time only tasklist is polled (every 2 s). Afterwards one `fluid.fog status` checks the pipe still
answers, the app is closed with Source/NativeTools/Debug/close-app.ps1 and the `[Exit]` lines of <exe>.log (rewritten at every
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
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

APP = "FluidApp"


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
    log_path = lib.exe_log_path(APP, config)
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, config, pipe_name)
        print(f"-- [{name}] launched {APP} {config} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)

        ready, reply = lib.wait_ready(pipe, "app.ui hide", ready_timeout)
        if not report(f"[{name}] pipe ready", ready, f"last reply: {reply}"):
            return

        def send(cmd):
            return lib.send_retry(pipe, cmd)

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
            if not (lib.app_pids(APP) & started):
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
        lib.close(started)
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
            lib.close(started)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--launch", action="store_true", help="start the app (without it nothing is checked)")
    ap.add_argument("--config", default="Release")
    ap.add_argument("--wind-seconds", type=int, default=300)
    ap.add_argument("--nowind-seconds", type=int, default=180)
    ap.add_argument("--only", choices=["wind", "nowind"])
    ap.add_argument("--ready-timeout", type=int, default=90)
    args = ap.parse_args()

    rep = lib.Reporter()
    report = rep.report

    if not args.launch:
        print("-- nothing to do without --launch")
        return 0
    exe = os.path.join(lib.exe_dir(args.config), f"{APP}.exe")
    if not report(f"{APP}.exe ({args.config}) exists", os.path.exists(exe), exe):
        return 1
    if not report(f"no other {APP}.exe is running (they share {APP}.exe.log)", not lib.app_pids(APP),
                  f"pids {sorted(lib.app_pids(APP))}"):
        return 1

    trials = [("wind", args.wind_seconds), ("nowind", args.nowind_seconds)]
    for name, seconds in trials:
        if args.only and name != args.only:
            continue
        try:
            run_trial(name, args.config, seconds, args.ready_timeout, report)
        except (OSError, RuntimeError) as e:
            report(f"[{name}] trial ran", False, str(e))

    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
