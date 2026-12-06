"""Scenario for smoke.solid auto-follow (SmokeSolidLink, task 20261004-todo087).

Checks:
  - --build: FluidApp builds with build-app.ps1 (--config Release|Debug).
  - --launch: FluidApp (headless, private pipe):
      smoke.solidtest -> OK; smoke.solid 2 -> ERR usage; smoke.solid 1 before voxel.scene -> ERR no voxel.scene;
      smoke.solid 1 local -> source=local active=1 cells>0 voxel == cell (one voxel per smoke cell);
      idle frames do not rebuild; scene.move of model 0 -> builds+1 and pushes up (scene moved);
      smoke.volume with nan -> ERR; smoke.volume 0 0 0 0.1 -> builds+1, cell=0.1, active=1 again (the resize dropped the mask);
      smoke.solid 1 local solid -> fill=solid leakRows=0;
      smoke.solid 1 keep without voxel.scene -> ERR and the local mask stays;
      voxel.scene 64 + smoke.solid 1 -> source=scene; voxel.update full -> builds+1 (new generation);
      smoke.solid 0 -> active=0; exe.log has "[SmokeSolid] build ok" / "mask pushed" and an [Exit] line.
  - --bistro: PBRApp (Bistro at +60 X): smoke box over the Bistro, smoke.solid 1 local and (after voxel.scene)
      smoke.solid 1 (surface) both active with cells>0; local voxel == cell and finer than the voxel.scene voxel.
      Does not look at the image: whether the smoke is visibly blocked is a manual check.

  python -I .claude/scenarios/smoke-solid-follow.py [--build] [--launch] [--bistro] [--config Release|Debug]

Prints one OK / NG line per check; exit code 0 when all pass. Nothing is written outside Build/tmp.
"""
import argparse
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sasami_lib as lib  # noqa: E402

# Bistro box: the default 64^3 cells of 0.5 m from (44, -1, -16), around the Bistro placed at +60 X
# (Sample/PBRApp/RenderingAppScene.cpp).
BISTRO_VOLUME = "smoke.volume 44 -1 -16 0.5"


def status(pipe):
    return lib.parse_status(lib.send_retry(pipe, "smoke.solid"))


def wait_solid(pipe, pred, seconds):
    """Poll smoke.solid until pred(parsed status) holds; returns (passed, parsed status)."""
    st = {}
    deadline = time.time() + seconds
    while time.time() < deadline:
        st = status(pipe)
        try:
            if pred(st):
                return True, st
        except (KeyError, ValueError):
            pass
        time.sleep(0.25)
    return False, st


def ival(st, key):
    return int(st.get(key, "-1").split("/")[0])


def rebuilt(st, builds, pushes):
    """One more successful build than `builds`, pushed (pushes went up) and in the sim."""
    return (ival(st, "builds") == builds + 1 and ival(st, "pushes") > pushes and st["active"] == "1"
            and st["error"] == "none")


def fluid_body(pipe, rep):
    ok = lambda r: r.startswith("OK")  # noqa: E731
    lib.check(pipe, rep, "smoke.solidtest", "OK", ok)
    lib.check(pipe, rep, "smoke.solid 2", "ERR usage", lambda r: r.startswith("ERR usage"))
    lib.check(pipe, rep, "smoke.solid 1", "ERR no voxel.scene result",
              lambda r: r.startswith("ERR") and "voxel.scene" in r)
    lib.check(pipe, rep, "smoke.solid 1 local", "OK source=local active=1",
              lambda r: "source=local" in r and " active=1" in r)
    st = status(pipe)
    rep.report("local: cells>0 and voxel == cell", ival(st, "cells") > 0 and st.get("voxel") == st.get("cell"),
               f"status={st}")
    builds, pushes = ival(st, "builds"), ival(st, "pushes")
    time.sleep(1.0)
    rep.report("local: idle frames do not rebuild", ival(status(pipe), "builds") == builds, f"builds={builds}")

    lib.check(pipe, rep, "scene.move 0 0.3 0 0", "OK", ok)
    passed, st = wait_solid(pipe, lambda s: rebuilt(s, builds, pushes), 5)
    rep.report("local: scene.move -> rebuilt once and pushed", passed, f"status={st}")
    lib.check(pipe, rep, "scene.move 0 -0.3 0 0", "OK", ok)
    passed, st = wait_solid(pipe, lambda s: ival(s, "builds") == builds + 2, 5)
    builds, pushes = ival(st, "builds"), ival(st, "pushes")

    lib.check(pipe, rep, "smoke.volume 0 0 0 nan", "ERR (non-finite)", lambda r: r.startswith("ERR"))
    lib.check(pipe, rep, "smoke.volume 0 0 0 0.1", "OK", ok)
    passed, st = wait_solid(pipe, lambda s: rebuilt(s, builds, pushes) and s["cell"] == "0.1"
                            and s["voxel"] == "0.1", 5)
    rep.report("local: smoke.volume -> rebuilt at cell 0.1 and pushed again (active=1)", passed, f"status={st}")

    lib.check(pipe, rep, "smoke.solid 1 local solid", "OK fill=solid", lambda r: " fill=solid" in r)
    passed, st = wait_solid(pipe, lambda s: s["active"] == "1" and s["fill"] == "solid", 5)
    rep.report("local solid: active=1 leakRows=0", passed and st.get("leakRows") == "0", f"status={st}")

    lib.check(pipe, rep, "smoke.solid 1 keep", "ERR no voxel.scene (switch refused)",
              lambda r: r.startswith("ERR") and "voxel.scene" in r)
    rep.report("refused switch keeps the local mask (source=local active=1)",
               (lambda s: s.get("source") == "local" and s.get("active") == "1")(status(pipe)))
    lib.check(pipe, rep, "voxel.scene 64", "OK", ok)
    lib.check(pipe, rep, "smoke.solid 1", "OK source=scene active=1",
              lambda r: "source=scene" in r and " active=1" in r)
    st = status(pipe)
    builds, pushes = ival(st, "builds"), ival(st, "pushes")
    lib.check(pipe, rep, "voxel.update full", "OK", ok)
    passed, st = wait_solid(pipe, lambda s: rebuilt(s, builds, pushes), 5)
    rep.report("scene: voxel.update full -> rebuilt once and pushed", passed, f"status={st}")

    lib.check(pipe, rep, "smoke.solid 0", "OK solid=0", lambda r: r == "OK solid=0")
    rep.report("after smoke.solid 0: enabled=0 active=0",
               (lambda s: s.get("enabled") == "0" and s.get("active") == "0")(status(pipe)))


def bistro_body(pipe, rep):
    ok = lambda r: r.startswith("OK")  # noqa: E731
    lib.check(pipe, rep, "smoke 1", "OK", ok)
    lib.check(pipe, rep, BISTRO_VOLUME, "OK", ok)
    # Surface fill: the Bistro meshes are not closed, so `solid` (crossing parity) leaks (leakRows > 0).
    lib.check(pipe, rep, "smoke.solid 1 local", "OK source=local", lambda r: "source=local" in r)
    passed, local = wait_solid(pipe, lambda s: s["active"] == "1", 30)
    rep.report("bistro local: active=1 cells>0 voxel == cell",
               passed and ival(local, "cells") > 0 and local.get("voxel") == local.get("cell"), f"status={local}")
    print(f"-- bistro local: cells={local.get('cells')} voxel={local.get('voxel')} buildMs={local.get('buildMs')}"
          f" leakRows={local.get('leakRows')}")
    lib.check(pipe, rep, "voxel.scene 256 solid", "OK", ok)
    lib.check(pipe, rep, "smoke.solid 1", "OK source=scene", lambda r: "source=scene" in r)
    passed, scene = wait_solid(pipe, lambda s: s["active"] == "1", 30)
    rep.report("bistro scene: active=1 cells>0", passed and ival(scene, "cells") > 0, f"status={scene}")
    print(f"-- bistro scene: cells={scene.get('cells')} voxel={scene.get('voxel')}")
    try:
        finer = float(local["voxel"]) < float(scene["voxel"])
    except (KeyError, ValueError):
        finer = False
    rep.report("bistro: local voxel is finer than the voxel.scene voxel", finer,
               f"local={local.get('voxel')} scene={scene.get('voxel')}")
    lib.check(pipe, rep, "smoke.solid 0", "OK solid=0", lambda r: r == "OK solid=0")


def check_log(rep, app, config):
    text = lib.log_since(lib.exe_log_path(app, config), 0)
    rep.report(f"{app} exe.log has [SmokeSolid] build ok and mask pushed",
               "[SmokeSolid] build ok" in text and "[SmokeSolid] mask pushed" in text)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true")
    ap.add_argument("--launch", action="store_true")
    ap.add_argument("--bistro", action="store_true")
    ap.add_argument("--config", default="Release", choices=["Release", "Debug"])
    ap.add_argument("--ready-timeout", type=float, default=180.0)
    args = ap.parse_args()

    rep = lib.Reporter()
    if args.build:
        proc, errors, exists = lib.build_app("FluidApp", args.config)
        rep.report(f"build FluidApp {args.config}", proc.returncode == 0 and not errors and exists,
                   f"exit={proc.returncode} errors={errors[:3]} log={exists}")
    if args.launch:
        lib.launch_checked(rep, "FluidApp", args.config, "smoke.solid", fluid_body, args.ready_timeout, "SmokeSolid")
        check_log(rep, "FluidApp", args.config)
    if args.bistro:
        lib.launch_checked(rep, "PBRApp", args.config, "scene.models", bistro_body, args.ready_timeout, "SmokeSolid")
        check_log(rep, "PBRApp", args.config)
    return rep.finish()


if __name__ == "__main__":
    sys.exit(main())
