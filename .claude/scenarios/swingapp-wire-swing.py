"""SwingApp wire swing over the debug pipe (task 20261031-todo226).

Launches SwingApp (default Release, headless, private pipe) through sasami_lib.launch_checked, then:
swing.selftest passes, swing.reset pause=1 puts the player on the start, swing.fire at= hangs the wire on the
first gate beam, swing.step swings (the body stays within the wire length), swing.release keeps the momentum,
running on the ground reaches the run speed, jump leaves the ground, bad arguments get the usage error, and the
exe.log of this run has the "SwingApp: stage built" line. Closes the app it started; writes nothing.

  python -I .claude/scenarios/swingapp-wire-swing.py [--config Release|Debug] [--build]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import math
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402
from sasami_lib import field, vec, num  # noqa: E402

APP = "SwingApp"
START = [0.0, 0.0, -4.0]
BEAM_POINT = "0,20,15"   # underside of the first gate beam (gate 0: h=22, beam y 20..22 at z=15)


def body(pipe, rep, config):
    def check(cmd, name, predicate):
        return lib.check(pipe, rep, cmd, name, predicate)

    ok = lambda r: r.startswith("OK")
    st = check("swing.selftest", "selftest passes (9 checks)", lambda r: r.startswith("OK checks=9 failed=0"))
    print(f"-- {st.split(' | ')[0]}")

    # The capsule finds the ground on its first move, so the reset reply may still say air.
    check("swing.reset pause=1", "reset: at the start, paused, no wire",
          lambda r: ok(r) and math.dist(vec(r, "pos"), START) < 0.05 and num(r, "paused") == 1
          and num(r, "wire") == 0)
    check("swing.step seconds=0.1", "reset: standing on the floor",
          lambda r: ok(r) and field(r, "state") == "ground" and abs(vec(r, "pos")[1]) < 0.05)
    check("swing.reset pause=2", "reset: usage error", lambda r: r == "ERR usage: swing.reset [pause=0|1]")
    check("swing.fire at=0,20", "fire: usage error", lambda r: r == "ERR usage: swing.fire [at=x,y,z]")
    check("swing.fire at=0,20,200", "fire: too far -> no target",
          lambda r: r == "ERR no target within the wire length")
    check("swing.step seconds=0", "step: seconds range", lambda r: r.startswith("ERR usage: swing.step"))
    check("swing.step seconds=11", "step: over 10 s", lambda r: r.startswith("ERR usage: swing.step"))

    # Played the way a player does it: run toward the gate, jump, shoot the wire at the top of the jump.
    # (Attached while standing, the floor carries the weight and the wire stays slack: the body only hops.)
    check("swing.step seconds=1 stick=0,1", "run-up toward the gate", lambda r: ok(r) and field(r, "state") == "ground")
    check("swing.step seconds=0.5 stick=0,1 jump=1", "run-up: in the air, no faster than the run speed",
          lambda r: ok(r) and field(r, "state") == "air" and math.hypot(vec(r, "vel")[0], vec(r, "vel")[2]) <= 6.05)
    f = check(f"swing.fire at={BEAM_POINT}", "fire: wire on the first beam",
              lambda r: ok(r) and field(r, "state") == "swing" and num(r, "wire") == 1
              and vec(r, "anchor") == [0.0, 20.0, 15.0])
    # Anchor 20 m up: the wire reels itself in to 20 - 0.8 (half body) - 1 (clearance) = 18.2 m.
    r = check("swing.step seconds=1.5", "swing: wire reeled to clear the floor, body within it, off the floor, forward",
              lambda r: ok(r) and field(r, "state") == "swing" and abs(num(r, "len") - 18.2) < 0.1
              and num(r, "dist") <= num(r, "len") + 0.01 and num(r, "grounded") == 0
              and vec(r, "pos")[2] > vec(f, "pos")[2] + 3.0)
    print(f"-- at fire: pos={field(f, 'pos')} vel={field(f, 'vel')} len={field(f, 'len')}")
    print(f"-- after 1.5 s swing: pos={field(r, 'pos')} vel={field(r, 'vel')} len={field(r, 'len')} taut={field(r, 'taut')}")
    before = num(r, "len") if ok(r) else 0.0
    check("swing.step seconds=1 reel=in", "reel in shortens the wire (8 m/s)",
          lambda r: ok(r) and num(r, "len") < before - 1.0)
    rel = check("swing.release", "release: wire off, velocity kept",
                lambda r: ok(r) and num(r, "wire") == 0 and num(r, "speed") > 1.0)
    check("swing.step seconds=0.05", "release: momentum carries (speed kept within 1 m/s)",
          lambda r: ok(r) and abs(num(r, "speed") - num(rel, "speed")) < 1.0)
    check("swing.step seconds=6", "lands on the course again",
          lambda r: ok(r) and field(r, "state") == "ground" and vec(r, "pos")[1] > -1.0)

    check("swing.reset pause=1", "reset again", lambda r: ok(r) and math.dist(vec(r, "pos"), START) < 0.05)
    check("swing.step seconds=1 stick=0,1", "run: reaches the run speed (6 m/s) toward +Z",
          lambda r: ok(r) and field(r, "state") == "ground" and abs(num(r, "speed") - 6.0) < 0.1
          and vec(r, "vel")[2] > 5.9)
    check("swing.step seconds=0.1 jump=1", "jump: leaves the ground",
          lambda r: ok(r) and field(r, "state") == "air" and vec(r, "pos")[1] > 0.3)
    check("swing.step seconds=3", "jump: lands", lambda r: ok(r) and field(r, "state") == "ground")

    # Read inside body: the log is this run's (the app recreates it at launch and is still running).
    text = lib.log_since(lib.exe_log_path(APP, config), 0)
    m = re.search(r"SwingApp: stage built, (\d+) boxes, (\d+) rings", text)
    rep.report("exe.log: stage built with boxes and 8 rings", bool(m) and int(m.group(2)) == 8,
               m.group(0) if m else "line missing")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        r, errors, _ = lib.build_app(APP, args.config)
        rep.report(f"{APP} {args.config} builds", r.returncode == 0 and not errors, "; ".join(errors[:3]))
    if lib.check_exe_fresh(rep, APP, args.config):
        lib.launch_checked(rep, APP, args.config, "swing.status",
                           lambda pipe, r: body(pipe, r, args.config), args.ready_timeout, "SwingScenario")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
