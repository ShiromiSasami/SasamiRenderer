"""Procedural placement (scene.place): Poisson-disk points + rules, on CrowdApp through the debug pipe.

Checks:
  1. the exe is not older than its sources.
  2. `scene.place selftest` answers OK (Poisson spacing / coverage / determinism / caps, density map, snap through
     TriangleBvh::RaycastDown on a 30-degree ramp, slope / height rules, align to the normal).
  3. `scene.place Models/Bunny.obj obj -10 -10 10 10 1.5 seed=3 uniformScale=3` places instances (no rules:
     placed == candidates), and the same command again gives the same candidates= (fixed seed reproduces).
  4. density=<missing file> answers ERR, and snap=1 slopeMax=30 (snapping onto the static models already in the
     scene, i.e. the bunnies of step 3 and whatever CrowdApp loads) reports counts with placed + rejected == candidates
     (an "ERR no placement kept" reply counts as placed=0).
The app is closed through close-app.ps1 at the end.

Run:  python -I .claude/scenarios/procedural-placement.py [--config Release] [--build]
Expect: every line OK, PASS, exit code 0 (about 30 s on Release).
"""
import argparse
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib

APP = "CrowdApp"
PIPE = "SasamiProcPlace"
PLACE = "scene.place Models/Bunny.obj obj -10 -10 10 10 1.5 seed=3 uniformScale=3"


def counts_add_up(reply):
    if not (reply.startswith("OK") or reply.startswith("ERR no placement kept")):
        return False
    placed = int(lib.field(reply, "placed") or 0)
    rejected = sum(int(lib.field(reply, k)) for k in ("density", "nosurface", "height", "slope"))
    return placed + rejected == int(lib.field(reply, "candidates"))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--config", default="Release", choices=["Debug", "Release"])
    ap.add_argument("--build", action="store_true")
    args = ap.parse_args()
    rep = lib.Reporter()
    if args.build:
        r, errors, _ = lib.build_app(APP, args.config)
        if not rep.report("build", r.returncode == 0 and not errors, "; ".join(errors[:3])):
            return rep.finish()
    if not lib.check_exe_fresh(rep, APP, args.config):
        return rep.finish()
    exe = lib.exe_path(APP, args.config)
    if lib.exe_pids(exe):
        rep.report(f"no {APP} already running", False, "close it first")
        return rep.finish()

    lib.launch(APP, args.config, pipe_name=PIPE)
    try:
        pipe = lib.Pipe(PIPE, 60)
        ready, reply = lib.wait_ready(pipe, "camera.get", 60)
        if rep.report("pipe answers camera.get", ready, reply):
            print("--", lib.check(pipe, rep, "scene.place selftest", "OK, nothing failed",
                                  lambda r: r.startswith("OK checks=") and "failed" not in r))
            first = lib.check(pipe, rep, PLACE, "placed == candidates > 0",
                              lambda r: r.startswith("OK") and int(lib.field(r, "placed")) == int(lib.field(r, "candidates")) > 0)
            lib.check(pipe, rep, PLACE, "same candidates with the same seed",
                      lambda r: r.startswith("OK") and lib.field(r, "candidates") == lib.field(first, "candidates"))
            lib.check(pipe, rep, PLACE + " density=__missing__.png", "ERR for a missing density image",
                      lambda r: r.startswith("ERR could not load density image"))
            print("--", first)
            print("--", lib.check(pipe, rep, PLACE + " snap=1 slopeMax=30", "snap: counts add up, at least one kept",
                                  lambda r: counts_add_up(r) and int(lib.field(r, "placed") or 0) > 0))
            lib.check(pipe, rep, PLACE.replace("seed=3", "seed=4294967295"), "largest uint32 seed accepted",
                      lambda r: r.startswith("OK placed="))
            lib.check(pipe, rep, PLACE.replace("seed=3", "seed=-1"), "negative seed rejected",
                      lambda r: r.startswith("ERR seed must be"))
        pipe.close()
    finally:
        lib.close_exe_checked(rep, APP, exe)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
