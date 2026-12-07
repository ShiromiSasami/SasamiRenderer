"""Scenario for scene-mode chunk streaming (task 20261108-wind-chunk-mesh-load, S3).

voxel.stream gathers per chunk load only the opaque draw items near the chunk, and reloads the chunks a moved
item touches. Checks:
  - --build: FluidApp builds with build-app.ps1 (--config Release|Debug).
  - --launch: FluidApp (headless, private pipe):
      voxel.stream selftest -> OK, mismatch=0 ... and the scene-mode fields sceneMismatch=0 sceneMoveMismatch=0
        sceneSlideMismatch=0 sceneDiscarded=0 sceneKeptLoaded=1 sceneStructural=1 sceneAddMismatch=0 (pass 6:
        per-load gathers, a moved item, one moved every Tick, and an added item against full grids);
      voxel.stream on voxel=1 chunk=16 radius=16 sdf=4 -> OK items>0, then status settles (loading=0 reloading=0
        wantedLoaded=wanted) with kickItems>0;
      scene.move 0 0.5 0 0 -> status movedTicks>=1 invalidated>0, settles again; scene.move back;
      voxel.stream window -> OK (projection on the scene-mode window); voxel.stream off;
      voxel.wind.overlay on mode=project wind=10,0,0 (starts its own scene-mode streamer) -> status ready=1; off;
      closes through WM_CLOSE, exe.log has an [Exit] line.

  python -I .claude/scenarios/voxel-stream-scene-mode.py [--build] [--launch] [--config Release|Debug]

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


def field(reply, name):
    m = re.search(r"(?:^| )" + re.escape(name) + r"=(-?\d+)", reply)
    return int(m.group(1)) if m else None


def settled(reply):
    wanted = field(reply, "wanted")
    return (reply.startswith("OK stream=1") and field(reply, "loading") == 0 and field(reply, "reloading") == 0
            and wanted is not None and wanted > 0 and field(reply, "wantedLoaded") == wanted)


def wait_stream(pipe, pred, seconds):
    reply = ""
    deadline = time.time() + seconds
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "voxel.stream status")
        if pred(reply):
            return True, reply
        time.sleep(0.5)
    return False, reply


def body(pipe, rep):
    ok = lambda r: r.startswith("OK")  # noqa: E731
    zero = ("mismatch", "streamMismatch", "sdfMismatch", "windowMismatch", "sceneMismatch", "sceneMoveMismatch",
            "sceneSlideMismatch", "sceneDiscarded", "sceneAddMismatch")
    reply = lib.check(pipe, rep, "voxel.stream selftest", "OK, every mismatch 0, sceneKeptLoaded=1 sceneStructural=1",
                      lambda r: r.startswith("OK") and all(field(r, k) == 0 for k in zero)
                      and field(r, "sceneKeptLoaded") == 1 and field(r, "sceneStructural") == 1)
    print("--" + reply[reply.find(" sceneItems="):])

    reply = lib.check(pipe, rep, "voxel.stream on voxel=1 chunk=16 radius=16 sdf=4", "OK items>0",
                      lambda r: r.startswith("OK stream=1") and (field(r, "items") or 0) > 0)
    print("-- " + reply)
    passed, reply = wait_stream(pipe, lambda r: settled(r) and (field(r, "kickItems") or 0) > 0, 60)
    rep.report("status settles (loading=0 reloading=0 wantedLoaded=wanted, kickItems>0)", passed,
               f"last reply: {reply[:500]}")
    print("-- " + reply[reply.find(" wanted="):])

    models = lib.send_retry(pipe, "scene.models")
    if rep.report("scene.models -> at least one static model", (field(models, "count") or 0) > 0, models[:200]):
        lib.check(pipe, rep, "scene.move 0 0.5 0 0", "OK", ok)
        passed, reply = wait_stream(
            pipe, lambda r: (field(r, "movedTicks") or 0) >= 1 and (field(r, "invalidated") or 0) > 0 and settled(r), 60)
        rep.report("after scene.move: movedTicks>=1 invalidated>0, settles again", passed, f"last reply: {reply[:500]}")
        print("-- " + reply[reply.find(" loads="):])
        lib.check(pipe, rep, "scene.move 0 -0.5 0 0", "OK", ok)
        passed, reply = wait_stream(pipe, lambda r: (field(r, "movedTicks") or 0) >= 2 and settled(r), 60)
        rep.report("after moving back: movedTicks>=2, settles again", passed, f"last reply: {reply[:500]}")

    lib.check(pipe, rep, "voxel.stream window", "OK window", lambda r: r.startswith("OK window"))
    lib.check(pipe, rep, "voxel.stream off", "OK stream=0", lambda r: r.startswith("OK stream=0"))

    lib.check(pipe, rep, "voxel.wind.overlay on mode=project wind=10,0,0", "OK", ok)
    deadline = time.time() + 60
    reply = ""
    while time.time() < deadline:
        reply = lib.send_retry(pipe, "voxel.wind.overlay status")
        if " ready=1" in reply:
            break
        time.sleep(0.5)
    rep.report("voxel.wind.overlay status -> ready=1 (first field on the scene-mode window)", " ready=1" in reply,
               f"last reply: {reply[:400]}")
    lib.check(pipe, rep, "voxel.wind.overlay off", "OK", ok)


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
        lib.launch_checked(rep, APP, args.config, "voxel.stream status", body, args.ready_timeout, "VoxelStreamScene")
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
