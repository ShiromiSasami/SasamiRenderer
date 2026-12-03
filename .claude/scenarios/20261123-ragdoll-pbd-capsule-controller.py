"""Scenario for gameplay.capsule (task 20261123-ragdoll-pbd-capsule-controller).

Launches CrowdApp (default Release, headless, private debug pipe) through Source/NativeTools/Debug/run-wsl.ps1, waits until
the pipe answers OK three times in a row, then runs the capsule self-test and drives a capsule on CrowdApp's
ground (a 420 m box whose top face is y = 0, spanning x and z in [-210, 210]) and checks each reply string.
Every run starts a fresh process, so the command state (BVH, capsule) is the same each time. The app this
script started is closed at the end (Source/NativeTools/Debug/close-app.ps1). Nothing is written to disk.

  python .claude/scenarios/20261123-ragdoll-pbd-capsule-controller.py [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402
from sasami_lib import field, vec, num  # noqa: E402

APP = "CrowdApp"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    pipe_name = f"SasamiRenderer.CapsuleScenario.{os.getpid()}"
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, args.config, pipe_name)
        print(f"-- launched {APP} {args.config} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)

        ready, reply = lib.wait_ready(pipe, "gameplay.capsule status", args.ready_timeout)
        if not rep.report(f"pipe ready ({lib.READY_STREAK} x gameplay.capsule status -> OK in a row)",
                          ready, f"last reply: {reply}"):
            return 1

        # A timed-out command stays queued and still runs later; every command below is resent only
        # when the reply was ERR timeout, and none of them depends on running exactly once except move,
        # whose checks read absolute positions where it matters.
        def check(cmd, name, predicate):
            return lib.check(pipe, rep, cmd, name, predicate)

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
        rep.report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(started)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
