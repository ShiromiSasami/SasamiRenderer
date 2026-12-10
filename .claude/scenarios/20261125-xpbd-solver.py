"""Scenario for gameplay.xpbd (task 20261125-xpbd-solver).

Launches CrowdApp (default Release, headless, private debug pipe) with the shared helpers
(sasami_lib.py: launch, Pipe, field/vec/num), waits until the pipe answers OK
three times in a row, runs the XPBD self-test (all N/N, and the convex hull checks hull_* listed as ok;
task 20260913-todo091), then hangs particle chains and rigid capsule limbs (joint cone /
twist limits, task 20261128-xpbd-rigid-joint-limits) over CrowdApp's ground (top face y = 0) and checks each reply. Every run starts a fresh process, so the command state is the same each time. The app
this script started is closed at the end (Source/NativeTools/Debug/close-app.ps1). Nothing is written to disk.

  python -I .claude/scenarios/20261125-xpbd-solver.py [--config Release|Debug]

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

APP = "CrowdApp"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    pipe_name = f"SasamiRenderer.XpbdScenario.{os.getpid()}"
    started = set()
    pipe = None
    try:
        started = lib.launch(APP, args.config, pipe_name)
        print(f"-- launched {APP} {args.config} pid={sorted(started)} pipe={pipe_name}")
        pipe = lib.Pipe(pipe_name, timeout=60)

        ready, reply = lib.wait_ready(pipe, "gameplay.xpbd status", args.ready_timeout)
        if not rep.report(f"pipe ready ({lib.READY_STREAK} x gameplay.xpbd status -> OK in a row)",
                          ready, f"last reply: {reply}"):
            return 1

        # Only step changes state when run twice; a timed-out step is reported as NG by its checks.
        def check(cmd, name, predicate):
            return lib.check(pipe, rep, cmd, name, predicate)

        st = check("gameplay.xpbd selftest", "all checks pass",
                   lambda r: re.match(r"OK xpbd selftest: (\d+)/\1 passed", r))
        print(f"-- {st.split(' | ')[0]}")
        # Convex hull bodies (task 20260913-todo091): each check must be listed and pass.
        # Edge-edge, hull vs BVH, capsule vs hull and sleep: task 20261205-xpbd-convex-remaining.
        for name in ("hull_ground", "hull_stack", "hull_on_static", "hull_broadphase", "hull_edge_edge",
                     "hull_bvh", "capsule_hull", "capsule_across_hull", "sleep_rest", "sleep_wake",
                     "sleep_joint_wake"):
            rep.report(f"selftest lists '{name}' as ok", f" | ok {name} " in st + " ", st)

        check("gameplay.xpbd step", "ERR chain or limb first (fresh process)", lambda r: r == "ERR chain or limb first")
        check("gameplay.xpbd chain at=0,1,0 count=1", "ERR count range", lambda r: r == "ERR count must be in [2, 1000]")
        check("gameplay.xpbd chain at=0,1,0 compliance=-1", "ERR compliance", lambda r: r == "ERR compliance must be >= 0")

        build = check("gameplay.xpbd build", "ground triangles", lambda r: r.startswith("OK") and num(r, "tris") >= 12)
        print(f"-- build: tris={field(build, 'tris')}")

        # Rigid chain of 10 particles (1.8 m) pinned 0.5 m above the ground: the free end must swing down
        # and come to rest on y = 0 without sinking in, and the links must keep their length.
        check("gameplay.xpbd chain at=0,0.5,0 count=10 length=0.2", "10 particles, 9 distances",
              lambda r: r.startswith("OK") and num(r, "particles") == 10 and num(r, "distances") == 9)
        check("gameplay.xpbd step seconds=0", "ERR seconds range", lambda r: r == "ERR seconds must be in (0, 10]")
        check("gameplay.xpbd step seconds=3", "drapes onto the ground (no sinking, links keep length)",
              lambda r: r.startswith("OK") and num(r, "steps") == 180 and num(r, "contacts") > 0
              and num(r, "candidates") > 0 and vec(r, "first") == [0.0, 0.5, 0.0]
              and num(r, "minBottomY") >= -0.01 and num(r, "touching") > 0 and num(r, "maxStretch") < 0.01
              and vec(r, "last")[1] < 0.2 and math.dist(vec(r, "first"), vec(r, "last")) <= 1.8 + 0.02)

        # High chain off the ground box (x = 300): free swing, the end stays within the chain length.
        check("gameplay.xpbd chain at=300,5,0 count=10 length=0.2", "chain off the ground",
              lambda r: r.startswith("OK") and num(r, "particles") == 10)
        check("gameplay.xpbd step seconds=1", "swings below the pin, no contacts, links keep length",
              lambda r: r.startswith("OK") and num(r, "touching") == 0 and num(r, "maxStretch") < 0.01
              and vec(r, "last")[1] < 5.0 and math.dist(vec(r, "first"), vec(r, "last")) <= 1.8 + 0.02)

        # Rigid capsule limb (task 20261128-xpbd-rigid-joint-limits).
        check("gameplay.xpbd limb at=0,1,0 length=0.05", "ERR length range",
              lambda r: r == "ERR length must be in (2 radius, 10]")
        check("gameplay.xpbd limb at=0,1,0 swing=200", "ERR swing range",
              lambda r: r == "ERR swing must be in [0, 180] degrees")
        # Off the ground box: 3 capsules hang from a world joint and swing down; every joint stays
        # within its 30 deg cone and 20 deg twist and keeps its attachment points together.
        check("gameplay.xpbd limb at=300,5,0 count=3 length=0.4 swing=30 twist=20", "3 bodies, 3 joints",
              lambda r: r.startswith("OK") and num(r, "bodies") == 3 and num(r, "joints") == 3
              and num(r, "particles") == 0)
        check("gameplay.xpbd step seconds=2", "limits held, joints closed, hangs below the pin",
              lambda r: r.startswith("OK") and num(r, "maxSwingDeg") <= 30.5 and num(r, "maxTwistDeg") <= 20.5
              and num(r, "limitExcessDeg") < 0.5 and num(r, "jointError") < 0.01 and vec(r, "lastBody")[1] < 5.0)
        # Low limb over the ground: it drapes onto y = 0 without sinking in.
        check("gameplay.xpbd limb at=0,0.3,0 count=3 length=0.4", "limb over the ground",
              lambda r: r.startswith("OK") and num(r, "bodies") == 3)
        check("gameplay.xpbd step seconds=3", "rests on the ground (no sinking)",
              lambda r: r.startswith("OK") and num(r, "contacts") > 0 and num(r, "bodyMinBottomY") >= -0.01
              and num(r, "jointError") < 0.01)
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        rep.report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        lib.close(started)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
