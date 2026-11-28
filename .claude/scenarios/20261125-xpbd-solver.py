"""Scenario for gameplay.xpbd (task 20261125-xpbd-solver).

Launches CrowdApp (default Release, headless, private debug pipe) with the helpers of the capsule scenario
(20261123-ragdoll-pbd-capsule-controller.py: launch, Pipe, field/vec/num), waits until the pipe answers OK
three times in a row, runs the XPBD self-test, then hangs particle chains over CrowdApp's ground (top face y = 0)
and checks each reply. Every run starts a fresh process, so the command state is the same each time. The app
this script started is closed at the end (Tools/Debug/close-app.ps1). Nothing is written to disk.

  python -I .claude/scenarios/20261125-xpbd-solver.py [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass.
"""
import argparse
import importlib.util
import math
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
_spec = importlib.util.spec_from_file_location(
    "capsule_scenario", os.path.join(HERE, "20261123-ragdoll-pbd-capsule-controller.py"))
cap = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(cap)

READY_STREAK = 3
TIMEOUT_RETRIES = 5


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    ok = True

    def report(name, passed, detail=""):
        nonlocal ok
        ok &= passed
        print(f"{'OK' if passed else 'NG'} {name}" + (f" ({detail})" if detail and not passed else ""))
        return passed

    pipe_name = f"SasamiRenderer.XpbdScenario.{os.getpid()}"
    started = set()
    pipe = None
    try:
        started = cap.launch(args.config, pipe_name)
        print(f"-- launched {cap.APP} {args.config} pid={sorted(started)} pipe={pipe_name}")
        pipe = cap.Pipe(pipe_name, timeout=60)

        deadline = time.time() + args.ready_timeout
        reply = ""
        streak = 0
        while time.time() < deadline and streak < READY_STREAK:
            reply = pipe.send("gameplay.xpbd status")
            streak = streak + 1 if reply.startswith("OK") else 0
            if streak == 0:
                time.sleep(2.0)
        if not report(f"pipe ready ({READY_STREAK} x gameplay.xpbd status -> OK in a row)",
                      streak >= READY_STREAK, f"last reply: {reply}"):
            return 1

        def send(cmd):
            # Only step changes state when run twice; a timed-out step is reported as NG by its checks.
            r = pipe.send(cmd)
            for attempt in range(1, TIMEOUT_RETRIES + 1):
                if r != "ERR timeout":
                    break
                print(f"-- {cmd}: ERR timeout, resend {attempt}/{TIMEOUT_RETRIES}")
                r = pipe.send(cmd)
            return r

        def check(cmd, name, predicate):
            r = send(cmd)
            try:
                passed = bool(predicate(r))
            except (TypeError, IndexError):
                passed = False
            report(f"{cmd} -> {name}", passed, f"got: {r[:400]}")
            return r

        num, vec, field = cap.num, cap.vec, cap.field

        st = check("gameplay.xpbd selftest", "all checks pass",
                   lambda r: re.match(r"OK xpbd selftest: (\d+)/\1 passed", r))
        print(f"-- {st.split(' | ')[0]}")

        check("gameplay.xpbd step", "ERR chain first (fresh process)", lambda r: r == "ERR chain first")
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
    except Exception as e:  # noqa: BLE001 - any failure is a NG line, not a traceback
        report("scenario ran", False, f"{type(e).__name__}: {e}")
    finally:
        if pipe:
            pipe.close()
        for pid in sorted(started):
            r = subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", cap.CLOSE_APP,
                                "-ProcessId", str(pid)], capture_output=True, text=True)
            print(f"-- {r.stdout.strip() or ('close pid ' + str(pid) + ' rc=' + str(r.returncode))}")
    print("PASS" if ok else "FAIL")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
